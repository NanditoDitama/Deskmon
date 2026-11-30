#ifndef TASKMANAGER_H
#define TASKMANAGER_H

#include <QObject>
#include <QVariantList>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <QDateTime>
#include "core/network/ApiClient.h"
#include "core/database/TaskRepository.h"
#include "features/auth/AuthManager.h"

class TaskManager : public QObject
{
    Q_OBJECT
public:
    explicit TaskManager(ApiClient *apiClient,
                         TaskRepository *taskRepo,
                         AuthManager *authManager,
                         QObject *parent = nullptr);
    ~TaskManager() override = default;

    QVariantList taskList() const;
    int activeTaskId() const { return m_activeTaskId; }
    bool isTaskPaused() const { return m_isTaskPaused; }
    qint64 globalTimeUsage() const { return m_globalTimeUsage; }
    void startGlobalTimer();

    void fetchAndStoreTasks();
    void syncActiveTask();
    void refreshTasks();
    void setActiveTask(int taskId);
    void stopActiveTaskForLogout();
    void finishTask(int taskId);
    void toggleTaskPause();
    void updateTaskStatus(int taskId);
    void revertTaskChange();
    void setMaxTimeForTask(int taskId);
    void checkTaskStatusBeforeStart();

    void submitTaskDetails(int taskId, const QString &details, const QString &action, int nextTaskId = -1);
    void taskDetailsDialogClosed(const QString &action);
    void submitNeedReview(int taskId, const QString &reason);
    QVariantList pendingNeedReviewTaskIds() const;
    bool isTaskPendingNeedReview(int taskId) const;
    bool isTaskExpired(int taskId);
    int getPendingStartedTaskCount();
    QString getTaskName(int taskId);

    void sendPing(int taskId);
    void startPingTimer();
    void stopPingTimer();
    void startRefreshTimer();
    void stopRefreshTimer();
    void sendPausePlayDataToAPI(int taskId, const QString& startTime, const QString& endTime, const QString& status, bool synchronous = false);

signals:
    void taskListChanged();
    void activeTaskChanged();
    void taskPausedChanged();
    void globalTimeUsageChanged();
    void trackingActiveChanged();
    void taskStatusChanged(int taskId, const QString &newStatus);
    void taskReviewNotification(const QString &message);
    void showNotification(const QString &type, const QString &message);
    void showPingErrorDialog(const QString &message);
    void hidePingErrorDialog();
    void requestTaskDetails(int taskId, const QString &action, int nextTaskId);
    void taskDetailsSubmissionSuccess();
    void taskDetailsSubmissionFailed(const QString &error);
    void taskDetailsSubmissionFailedWithRetry(const QString &errorMessage, int taskId, const QString &details, const QString &action, int nextTaskId);
    void readyToProceedWithQuit();
    void readyToProceedWithLogout();
    void saveWorkTimeRequested();
    void pendingNeedReviewTasksChanged();

private slots:
    void handleTaskFetchReply(QNetworkReply *reply);
    void handleTaskStatusReply(QNetworkReply *reply, int taskId);
    void processPendingNeedReviewQueue();

private:
    void sendTaskDetailsToAPI(int taskId, const QString &details, const QString &action, int nextTaskId);
    void sendNeedReviewToAPI(int taskId, const QString &reason, bool notifyFailure);
    void loadPendingNeedReviewQueue(int userId);
    void savePendingNeedReviewQueue(int userId) const;
    void clearPendingNeedReviewTask(int taskId);
    void deactivateCurrentTaskWithoutSwitch(const QString &statusToStore = QString());
    void invalidateTaskCache();

    ApiClient *m_apiClient;
    TaskRepository *m_taskRepo;
    AuthManager *m_authManager;

    int m_activeTaskId = -1;
    bool m_isTaskPaused = false;
    qint64 m_taskStartTime = 0;
    qint64 m_taskTimeOffset = 0;
    qint64 m_pauseStartTime = 0;
    qint64 m_globalTimeUsage = 0;
    QDateTime m_lastPlayStartTime;

    mutable QVariantList m_cachedTaskList;
    mutable bool m_taskCacheValid = false;
    mutable int m_cachedUserId = -1;
    mutable bool m_cachedPausedState = false;

    QTimer m_pingTimer;
    int m_pingRetryCount = 0;
    QTimer m_taskRefreshTimer;
    QTimer m_needReviewRetryTimer;
    QHash<int, QString> m_pendingNeedReviewReasons;
    QSet<int> m_awaitingNeedReviewConfirm;
    QSet<int> m_inFlightNeedReviewPosts;
    QSet<int> m_notifiedNeedReviewFailure;
    quint64 m_activationSequence = 0;
    quint64 m_fetchSequence = 0;
};

#endif // TASKMANAGER_H
