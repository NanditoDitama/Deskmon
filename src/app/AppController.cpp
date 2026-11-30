#include "AppController.h"
#include <QApplication>
#include <QDesktopServices>
#include <QProcess>
#include <QDir>
#include <QFile>
#include <QMessageBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QPointer>
#include <QScopedPointer>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QThreadPool>
#include <QVersionNumber>
#include <QDebug>
#include <atomic>

AppController::AppController(QObject *parent)
    : QObject(parent)
    , m_apiClient(new ApiClient(this))
    , m_userRepo(new UserRepository(this))
    , m_taskRepo(new TaskRepository(this))
    , m_workTimeRepo(new WorkTimeRepository(this))
    , m_workLogRepo(new WorkLogRepository(this))
    , m_prodRepo(new ProductivityAppRepository(this))
    , m_authManager(new AuthManager(m_apiClient, m_userRepo, this))
    , m_workTimeTracker(new WorkTimeTracker(m_apiClient, m_workTimeRepo, m_authManager, this))
    , m_activityTracker(new ActivityTracker(m_workLogRepo, m_authManager, this))
    , m_taskManager(new TaskManager(m_apiClient, m_taskRepo, m_authManager, this))
    , m_prodStatsService(new ProductivityStatsService(m_apiClient, m_workLogRepo, m_prodRepo, m_authManager, this))
    , m_updateManager(new UpdateManager(m_apiClient, appVersion(), this))
{
    DatabaseManager::instance().initialize();
    m_workLogRepo->initialize();
    m_prodRepo->initialize();

    setupConnections();
}

AppController::~AppController()
{
    m_workTimeTracker->stopSyncTimer();
    m_taskManager->stopPingTimer();
    m_taskManager->stopRefreshTimer();
    m_prodStatsService->stopTimers();
    m_workTimeTracker->saveWorkTimeData();
}

void AppController::setupConnections()
{
    // Activity Tracker Signals
    connect(m_activityTracker, &ActivityTracker::currentAppNameChanged, this, &AppController::currentAppNameChanged);
    connect(m_activityTracker, &ActivityTracker::currentWindowTitleChanged, this, &AppController::currentWindowTitleChanged);
    connect(m_activityTracker, &ActivityTracker::currentWindowUrlChanged, this, &AppController::currentWindowUrlChanged);
    connect(m_activityTracker, &ActivityTracker::trackingActiveChanged, this, &AppController::trackingActiveChanged);
    connect(m_activityTracker, &ActivityTracker::currentAppIconPathChanged, this, &AppController::currentAppIconPathChanged);
    connect(m_activityTracker, &ActivityTracker::refreshRequested, this, &AppController::refreshAll);

    // Work Log Repo Signals (dipicu otomatis setiap kali logWindowChange atau setLogFilter selesai)
    connect(m_workLogRepo, &WorkLogRepository::logsChanged, this, [this]() {
        emit logCountChanged();
        emit logContentChanged();
        emit productivityStatsChanged();
    });

    // Productivity App Repo Signals
    connect(m_prodRepo, &ProductivityAppRepository::productivityAppsChanged, this, &AppController::productivityAppsChanged);
    connect(m_prodRepo, &ProductivityAppRepository::idleThresholdChanged, this, &AppController::idleThresholdChanged);

    // Auth Manager Signals
    connect(m_authManager, &AuthManager::currentUserIdChanged, this, &AppController::currentUserIdChanged);
    connect(m_authManager, &AuthManager::currentUsernameChanged, this, &AppController::currentUsernameChanged);
    connect(m_authManager, &AuthManager::currentUserEmailChanged, this, &AppController::currentUserEmailChanged);
    connect(m_authManager, &AuthManager::userEmailChanged, this, &AppController::userEmailChanged);
    connect(m_authManager, &AuthManager::authTokenChanged, this, &AppController::authTokenChanged);
    connect(m_authManager, &AuthManager::authTokenError, this, &AppController::authTokenError);
    connect(m_authManager, &AuthManager::showAuthTokenErrorWindow, this, &AppController::showAuthTokenErrorWindow);
    connect(m_authManager, &AuthManager::readyToProceedWithLogout, this, &AppController::readyToProceedWithLogout);

    connect(m_authManager, &AuthManager::loggedIn, this, [this]() {
        m_workTimeTracker->checkAndCreateNewDayRecord();
        m_workTimeTracker->loadWorkTimeData();
        m_workTimeTracker->startSyncTimer();
        m_prodRepo->updateProductivityCache(m_authManager->currentUserId());
        m_prodRepo->refreshProductivityModels(m_authManager->currentUserId());
        m_taskManager->checkTaskStatusBeforeStart();
        m_taskManager->startPingTimer();
        m_taskManager->startRefreshTimer();
        m_taskManager->fetchAndStoreTasks();
        m_prodStatsService->startTimers();
        fetchAndStoreProductivityApps();
        checkForUpdatesSilent();
    });

    connect(m_authManager, &AuthManager::loggedOut, this, [this]() {
        m_workTimeTracker->stopSyncTimer();
        m_taskManager->stopPingTimer();
        m_prodStatsService->stopTimers();
        m_prodRepo->updateProductivityCache(-1);
        m_prodRepo->refreshProductivityModels(-1);
        emit taskListChanged();
        emit activeTaskChanged();
        emit taskPausedChanged();
    });

    // Work Time Tracker Signals
    connect(m_workTimeTracker, &WorkTimeTracker::workTimeElapsedSecondsChanged, this, &AppController::workTimeElapsedSecondsChanged);
    connect(m_workTimeTracker, &WorkTimeTracker::earlyLeaveReasonSubmitted, this, &AppController::earlyLeaveReasonSubmitted);
    connect(m_workTimeTracker, &WorkTimeTracker::earlyLeaveSubmitFailed, this, &AppController::earlyLeaveSubmitFailed);

    // Task Manager Signals
    connect(m_taskManager, &TaskManager::taskListChanged, this, &AppController::taskListChanged);
    connect(m_taskManager, &TaskManager::pendingNeedReviewTasksChanged, this, &AppController::pendingNeedReviewTasksChanged);
    connect(m_taskManager, &TaskManager::activeTaskChanged, this, &AppController::activeTaskChanged);
    connect(m_taskManager, &TaskManager::taskPausedChanged, this, &AppController::taskPausedChanged);
    connect(m_taskManager, &TaskManager::globalTimeUsageChanged, this, &AppController::globalTimeUsageChanged);
    connect(m_taskManager, &TaskManager::trackingActiveChanged, this, &AppController::trackingActiveChanged);
    connect(m_taskManager, &TaskManager::taskStatusChanged, this, &AppController::taskStatusChanged);
    connect(m_taskManager, &TaskManager::taskReviewNotification, this, &AppController::taskReviewNotification);
    connect(m_taskManager, &TaskManager::showNotification, this, QOverload<const QString&, const QString&>::of(&AppController::showNotification));
    connect(m_taskManager, &TaskManager::showPingErrorDialog, this, &AppController::showPingErrorDialog);
    connect(m_taskManager, &TaskManager::hidePingErrorDialog, this, &AppController::hidePingErrorDialog);
    connect(m_taskManager, &TaskManager::requestTaskDetails, this, &AppController::requestTaskDetails);
    connect(m_taskManager, &TaskManager::taskDetailsSubmissionSuccess, this, &AppController::taskDetailsSubmissionSuccess);
    connect(m_taskManager, &TaskManager::taskDetailsSubmissionFailed, this, &AppController::taskDetailsSubmissionFailed);
    connect(m_taskManager, &TaskManager::taskDetailsSubmissionFailedWithRetry, this, &AppController::taskDetailsSubmissionFailedWithRetry);
    connect(m_taskManager, &TaskManager::readyToProceedWithQuit, this, &AppController::readyToProceedWithQuit);
    connect(m_taskManager, &TaskManager::readyToProceedWithLogout, this, &AppController::readyToProceedWithLogout);
    connect(m_taskManager, &TaskManager::saveWorkTimeRequested, m_workTimeTracker, &WorkTimeTracker::saveWorkTimeData);

    // Productivity Stats Signals
    connect(m_prodStatsService, &ProductivityStatsService::productivityStatsChanged, this, &AppController::productivityStatsChanged);
    connect(m_prodStatsService, &ProductivityStatsService::refreshRequested, this, &AppController::refreshAll);

    // Updater Signals
    connect(m_updateManager, &UpdateManager::updateStateChanged, this, &AppController::updateStateChanged);
    connect(m_updateManager, &UpdateManager::updateProgressChanged, this, &AppController::updateProgressChanged);
    connect(m_updateManager, &UpdateManager::availableVersionChanged, this, &AppController::availableUpdateVersionChanged);
    connect(m_updateManager, &UpdateManager::releaseNotesChanged, this, &AppController::updateReleaseNotesChanged);
    connect(m_updateManager, &UpdateManager::releasePageUrlChanged, this, &AppController::updateReleasePageUrlChanged);
    connect(m_updateManager, &UpdateManager::updateErrorMessageChanged, this, &AppController::updateErrorMessageChanged);
    connect(m_updateManager, &UpdateManager::updateAvailable, this, &AppController::updateAvailable);
    connect(m_updateManager, &UpdateManager::updateFailed, this, &AppController::updateFailed);
    connect(m_updateManager, &UpdateManager::updateReadyToRestart, this, &AppController::updateReadyToRestart);
    connect(m_updateManager, &UpdateManager::showNotification, this, QOverload<const QString&, const QString&>::of(&AppController::showNotification));
    connect(m_updateManager, &UpdateManager::quitRequestedForUpdate, this, []() {
        QApplication::quit();
    });
}

// Property Getters
QString AppController::appVersion() const {
#ifdef APP_VERSION
    return QStringLiteral(APP_VERSION);
#else
    return QStringLiteral("0.0.0.0");
#endif
}
QString AppController::currentAppName() const { return m_activityTracker->currentAppName(); }
QString AppController::currentWindowTitle() const { return m_activityTracker->currentWindowTitle(); }
QString AppController::currentWindowUrl() const { return m_activityTracker->currentWindowUrl(); }
int AppController::logCount() const { return m_workLogRepo->logCount(m_authManager->currentUserId()); }
QString AppController::logContent() const { return m_workLogRepo->logContent(m_authManager->currentUserId()); }
int AppController::todayLogCount() const { return m_workLogRepo->todayLogCount(m_authManager->currentUserId()); }
QString AppController::todayLogContent() const { return m_workLogRepo->todayLogContent(m_authManager->currentUserId()); }
QVariantMap AppController::productivityStats() const { return m_prodStatsService->productivityStats(m_startDateFilter, m_endDateFilter); }
QVariantList AppController::taskList() const { return m_taskManager->taskList(); }
QVariantList AppController::pendingNeedReviewTaskIds() const { return m_taskManager->pendingNeedReviewTaskIds(); }
int AppController::activeTaskId() const { return m_taskManager->activeTaskId(); }
bool AppController::isTaskPaused() const { return m_taskManager->isTaskPaused(); }
qint64 AppController::globalTimeUsage() const { return m_taskManager->globalTimeUsage(); }
bool AppController::isTrackingActive() const { return m_activityTracker->isTrackingActive(); }
int AppController::currentUserId() const { return m_authManager->currentUserId(); }
QAbstractItemModel* AppController::productiveAppsModel() const { return m_prodRepo->productiveAppsModel(); }
QAbstractItemModel* AppController::nonProductiveAppsModel() const { return m_prodRepo->nonProductiveAppsModel(); }
QString AppController::authToken() const { return m_authManager->authToken(); }
QString AppController::userEmail() const { return m_authManager->userEmail(); }
QString AppController::currentUsername() const { return m_authManager->currentUsername(); }
QString AppController::currentUserEmail() const { return m_authManager->currentUserEmail(); }
int AppController::workTimeElapsedSeconds() const { return m_workTimeTracker->workTimeElapsedSeconds(); }
QSqlQueryModel* AppController::logModel() const { return m_workLogRepo->logModel(); }

// Auth & Profile Delegations
QString AppController::authenticate(const QString &loginInput, const QString &password) {
    QString result = m_authManager->authenticate(loginInput, password);
    if (result.isEmpty()) {
        checkForUpdatesSilent();
    }
    return result;
}
void AppController::logout() {
    m_workTimeTracker->saveWorkTimeData();
    m_workTimeTracker->sendWorkTimeToAPI();
    m_taskManager->stopActiveTaskForLogout();
    m_prodStatsService->sendDailyUsageReport();
    m_authManager->logout();
}
QString AppController::savedUsername() const { return m_authManager->savedUsername(); }
QString AppController::savedPassword() const { return m_authManager->savedPassword(); }
bool AppController::isUsernameTaken(const QString &username) { return m_authManager->isUsernameTaken(username); }
QString AppController::getUserPassword(const QString &username) { return m_authManager->getUserPassword(username); }
QString AppController::getUserDepartment(const QString &username) { return m_authManager->getUserDepartment(username); }
QString AppController::getUserEmail(const QString &username) { return m_authManager->getUserEmail(username); }
QString AppController::getUsernameById(int userId) const { return m_authManager->getUsernameById(userId); }
QString AppController::getCurrentUsername() const { return m_authManager->currentUsername(); }
QString AppController::getCurrentUserEmail() const { return m_authManager->currentUserEmail(); }

// Tasks Delegations
void AppController::fetchAndStoreTasks() { m_taskManager->fetchAndStoreTasks(); }
void AppController::refreshTasks() { m_taskManager->refreshTasks(); }
void AppController::setActiveTask(int taskId) { m_taskManager->setActiveTask(taskId); }
void AppController::finishTask(int taskId) { m_taskManager->finishTask(taskId); }
void AppController::toggleTaskPause() { m_taskManager->toggleTaskPause(); }
void AppController::updateTaskStatus(int taskId) { m_taskManager->updateTaskStatus(taskId); }
void AppController::revertTaskChange() { m_taskManager->revertTaskChange(); }
void AppController::submitTaskDetails(int taskId, const QString &details, const QString &action, int nextTaskId) {
    m_taskManager->submitTaskDetails(taskId, details, action, nextTaskId);
}
void AppController::taskDetailsDialogClosed(const QString &action) { m_taskManager->taskDetailsDialogClosed(action); }
void AppController::submitNeedReview(int taskId, const QString &reason) { m_taskManager->submitNeedReview(taskId, reason); }
bool AppController::isTaskExpired(int taskId) { return m_taskManager->isTaskExpired(taskId); }
int AppController::getPendingStartedTaskCount() { return m_taskManager->getPendingStartedTaskCount(); }
QString AppController::getTaskName(int taskId) { return m_taskManager->getTaskName(taskId); }
void AppController::sendPing(int taskId) { m_taskManager->sendPing(taskId); }
void AppController::sendPausePlayDataToAPI(int taskId, const QString& startTime, const QString& endTime, const QString& status) {
    m_taskManager->sendPausePlayDataToAPI(taskId, startTime, endTime, status);
}
void AppController::startPingTimer() { m_taskManager->startPingTimer(); }

// Work Time Delegations
void AppController::loadWorkTimeData() { m_workTimeTracker->loadWorkTimeData(); }
void AppController::checkAndCreateNewDayRecord() { m_workTimeTracker->checkAndCreateNewDayRecord(); }
void AppController::saveWorkTimeData() { m_workTimeTracker->saveWorkTimeData(); }
void AppController::sendWorkTimeToAPI() { m_workTimeTracker->sendWorkTimeToAPI(); }
void AppController::submitEarlyLeaveReason(const QString &reason) { m_workTimeTracker->submitEarlyLeaveReason(reason); }
int AppController::totalWorkSeconds() const { return m_workTimeTracker->totalWorkSeconds(); }

// Tracking & Logs Delegations
void AppController::logActiveWindow() { m_activityTracker->logActiveWindow(m_taskManager->isTaskPaused()); }
void AppController::logIdle(qint64 startTime, qint64 endTime) { m_activityTracker->logIdle(startTime, endTime); }
void AppController::startGlobalTimer() { m_taskManager->startGlobalTimer(); }
void AppController::setIdleThreshold(int seconds) { m_prodRepo->setIdleThreshold(seconds); }
int AppController::getIdleThreshold() const { return m_prodRepo->getIdleThreshold(); }
void AppController::showLogs() {
    m_workLogRepo->showLogs(m_authManager->currentUserId());
    emit logContentChanged();
}
void AppController::clearLogFilter() {
    m_startDateFilter.clear();
    m_endDateFilter.clear();
    m_workLogRepo->clearLogFilter(m_authManager->currentUserId());
}
void AppController::setLogFilter(const QString &startDate, const QString &endDate) {
    m_startDateFilter = startDate;
    m_endDateFilter = endDate;
    m_workLogRepo->setLogFilter(startDate, endDate, m_authManager->currentUserId());
}
QString AppController::debugShowRawData() const { return m_workLogRepo->debugShowRawData(m_authManager->currentUserId()); }
QString AppController::formatDuration(int seconds) const {
    if (seconds < 60) {
        return QString("%1s").arg(seconds);
    } else if (seconds < 3600) {
        int minutes = seconds / 60;
        int secs = seconds % 60;
        return QString("%1m %2s").arg(minutes).arg(secs);
    } else {
        int hours = seconds / 3600;
        int mins = (seconds % 3600) / 60;
        int secs = seconds % 60;
        return QString("%1h %2m %3s").arg(hours).arg(mins).arg(secs);
    }
}

// Productivity & Apps Delegations
int AppController::calculateTodayProductiveSeconds() const { return m_prodStatsService->calculateTodayProductiveSeconds(); }
void AppController::sendProductiveTimeToAPI() { m_prodStatsService->sendProductiveTimeToAPI(); }
void AppController::sendDailyUsageReport() { m_prodStatsService->sendDailyUsageReport(); }
QVariantList AppController::getAvailableApps() const { return m_prodRepo->getAvailableApps(m_authManager->currentUserId()); }
QVariantList AppController::getProductivityApps() const { return m_prodRepo->getProductivityApps(m_authManager->currentUserId()); }

void AppController::addProductivityApp(const QString &appName, const QString &windowTitle, const QString &url, int productivityType) {
    if (m_prodRepo->addProductivityApp(appName, windowTitle, url, productivityType)) {
        sendProductivityAppToAPI(appName, windowTitle, url, productivityType);
        m_prodRepo->refreshProductivityModels(m_authManager->currentUserId());
        m_prodRepo->updateProductivityCache(m_authManager->currentUserId());
    }
}

void AppController::sendProductivityAppToAPI(const QString &appName, const QString &windowTitle, const QString &url, int productivityType) {
    int userId = m_authManager->currentUserId();
    if (userId == -1 || m_authManager->authToken().isEmpty()) return;

    QString status = (productivityType == 1) ? "productive" : (productivityType == 2 ? "non-productive" : "neutral");
    QJsonObject payload;
    payload["application_name"] = appName;
    payload["productivity_status"] = status;
    payload["user_id"] = userId;
    if (!windowTitle.isEmpty()) payload["process_name"] = windowTitle;
    if (!url.isEmpty()) payload["url"] = url;

    QNetworkReply *reply = m_apiClient->post(m_apiClient->buildUrl("/app-request/store"), QJsonDocument(payload).toJson(), true);
    QTimer::singleShot(30000, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        if (reply->error() != QNetworkReply::NoError) {
            qWarning() << "Failed to send productivity app to API:" << reply->errorString();
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401) {
                m_authManager->showAuthTokenErrorMessage();
                emit authTokenError(QStringLiteral("Authentication token expired"));
            }
        }
        reply->deleteLater();
    });
}

void AppController::fetchAndStoreProductivityApps() {
    int userId = m_authManager->currentUserId();
    if (userId == -1 || m_authManager->authToken().isEmpty()) return;

    QNetworkReply *reply = m_apiClient->get(m_apiClient->buildUrl("/app-request/all"), true);
    QTimer::singleShot(30000, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::finished, this, [this, reply, userId]() {
        QScopedPointer<QNetworkReply, QScopedPointerDeleteLater> replyPtr(reply);
        if (reply->error() != QNetworkReply::NoError) {
            qWarning() << "Failed to fetch productivity apps:" << reply->errorString();
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401) {
                m_authManager->showAuthTokenErrorMessage();
                emit authTokenError(QStringLiteral("Authentication token expired"));
            }
            return;
        }

        QByteArray rawPayload = reply->readAll();
        static std::atomic<quint64> s_appSyncWorkerSeq{0};
        const quint64 workerSeq = ++s_appSyncWorkerSeq;
        const QString dbPath = DatabaseManager::instance().databasePath();
        QPointer<AppController> self(this);

        // Parse JSON & batch sync SQLite di background worker thread (QThreadPool)
        QThreadPool::globalInstance()->start([self, rawPayload, userId, workerSeq, dbPath]() {
            QJsonDocument jsonDoc = QJsonDocument::fromJson(rawPayload);
            if (!jsonDoc.isObject()) return;

            QJsonObject jsonObj = jsonDoc.object();
            if (!jsonObj["success"].toBool()) return;

            QJsonArray appsArray = jsonObj["data"].toArray();
            if (!self) return;

            bool syncedOnWorker = false;
            if (!dbPath.isEmpty()) {
                const QString connName = QStringLiteral("worker_apps_%1").arg(workerSeq);
                {
                    QSqlDatabase workerDb = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
                    workerDb.setDatabaseName(dbPath);
                    if (workerDb.open()) {
                        QSqlQuery pragmaQ(workerDb);
                        pragmaQ.exec(QStringLiteral("PRAGMA busy_timeout = 5000;"));
                        pragmaQ.exec(QStringLiteral("PRAGMA foreign_keys = ON;"));
                        syncedOnWorker = ProductivityAppRepository::syncAppsToDatabase(workerDb, appsArray);
                        workerDb.close();
                    }
                }
                QSqlDatabase::removeDatabase(connName);
            }

            if (!self) return;

            QMetaObject::invokeMethod(self, [self, appsArray, userId, syncedOnWorker]() {
                if (!self || self->m_authManager->currentUserId() != userId) return;
                if (syncedOnWorker) {
                    self->m_prodRepo->refreshProductivityModels(userId);
                    self->m_prodRepo->updateProductivityCache(userId);
                } else {
                    self->m_prodRepo->storeProductivityAppsFromApi(appsArray, userId);
                }
            }, Qt::QueuedConnection);
        });
    });
}

int AppController::getAppProductivityType(const QString &appName, const QString &url) const {
    return m_prodRepo->getAppProductivityType(appName, url, m_authManager->currentUserId());
}

QVariantList AppController::getPendingApplicationRequests() {
    return m_prodRepo->getPendingApplicationRequests();
}

// General / System
void AppController::notify(const QString &type, const QString &message) {
    emit showNotification(type, message);
}

void AppController::launchMaintenanceTool() {
    const QString appDir = QApplication::applicationDirPath();
#ifdef Q_OS_WIN
    const QString maintenanceToolPath = QDir(appDir).filePath(QStringLiteral("DeskmonTool.exe"));
    if (QFile::exists(maintenanceToolPath)) {
        QProcess::startDetached(maintenanceToolPath);
        QApplication::quit();
        return;
    }
#elif defined(Q_OS_MACOS)
    const QString maintenanceApp = QDir(appDir).filePath(QStringLiteral("DeskmonTool.app"));
    const QString maintenanceBin = QDir(appDir).filePath(QStringLiteral("DeskmonTool"));
    if (QFile::exists(maintenanceApp)) {
        QProcess::startDetached(QStringLiteral("open"), {maintenanceApp});
        QApplication::quit();
        return;
    }
    if (QFile::exists(maintenanceBin)) {
        QProcess::startDetached(maintenanceBin);
        QApplication::quit();
        return;
    }
#else
    const QString maintenanceBin = QDir(appDir).filePath(QStringLiteral("DeskmonTool"));
    if (QFile::exists(maintenanceBin)) {
        QProcess::startDetached(maintenanceBin);
        QApplication::quit();
        return;
    }
#endif

    // Cross-platform fallback: open configured releases page in system browser
    openUpdateReleasePage();
}

void AppController::checkForUpdates() {
    if (m_updateManager) {
        m_updateManager->checkForUpdates(false);
    }
}

void AppController::checkForUpdatesSilent() {
    if (m_updateManager) {
        m_updateManager->checkForUpdates(true);
    }
}

void AppController::startPeriodicUpdateCheck(int intervalMs) {
    if (m_updateManager) {
        m_updateManager->startPeriodicCheck(intervalMs);
    }
}

void AppController::restartToApplyUpdate() {
    if (m_updateManager) {
        m_updateManager->armRestartToUpdate();
    }
}

void AppController::openUpdateReleasePage() {
    const QString urlStr = m_updateManager ? m_updateManager->releasePageUrl() : UpdateManager::defaultReleasePageUrl();
    QDesktopServices::openUrl(QUrl(urlStr));
}

void AppController::requestApplicationQuit() {
    emit applicationQuitRequested();
}

QString AppController::updateState() const {
    return m_updateManager ? m_updateManager->updateState() : QStringLiteral("idle");
}

int AppController::updateProgress() const {
    return m_updateManager ? m_updateManager->updateProgress() : 0;
}

QString AppController::availableUpdateVersion() const {
    return m_updateManager ? m_updateManager->availableVersion() : QString();
}

QString AppController::updateReleaseNotes() const {
    return m_updateManager ? m_updateManager->releaseNotes() : QString();
}

QString AppController::updateReleasePageUrl() const {
    return m_updateManager ? m_updateManager->releasePageUrl() : UpdateManager::defaultReleasePageUrl();
}

QString AppController::updateErrorMessage() const {
    return m_updateManager ? m_updateManager->updateErrorMessage() : QString();
}

bool AppController::isUpdateBusy() const {
    return m_updateManager && m_updateManager->isUpdateBusy();
}

bool AppController::isUpdateReadyToRestart() const {
    return m_updateManager && m_updateManager->isReadyToRestart();
}

void AppController::armApplyUpdateOnQuitIfReady() {
    if (m_updateManager) {
        m_updateManager->armApplyOnQuitIfReady();
    }
}

bool AppController::launchArmedExitUpdateHelper() {
    if (!m_updateManager) {
        return false;
    }
    return m_updateManager->launchArmedExitHelper(
        QCoreApplication::applicationDirPath(),
        QCoreApplication::applicationFilePath(),
        QCoreApplication::applicationPid());
}

QString AppController::apiBaseUrl() const {
    return m_apiClient ? m_apiClient->baseUrl() : ApiClient::defaultBaseUrl();
}

QString AppController::resolveInstanceKey() {
    QString key = qEnvironmentVariable("DESKMON_INSTANCE_KEY").trimmed();
    return key.isEmpty() ? QStringLiteral("DeskmonAppInstance") : key;
}

QString AppController::statusMessage() const {
    return m_statusMessage;
}

void AppController::refreshAll() {
    int userId = m_authManager->currentUserId();
    if (userId == -1) return;

    m_taskManager->refreshTasks();
    fetchAndStoreProductivityApps();
    m_workTimeTracker->fetchWorkTimeFromAPI();
    m_activityTracker->logActiveWindow(m_taskManager->isTaskPaused());
    m_workLogRepo->showLogs(userId);

    emit currentAppNameChanged();
    emit currentWindowTitleChanged();
    emit globalTimeUsageChanged();
    emit trackingActiveChanged();
}
