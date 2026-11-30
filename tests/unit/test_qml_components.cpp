#include <QtQuickTest>
#include <QQmlEngine>
#include <QQmlContext>
#include <QCoreApplication>
#include <QStandardPaths>
#include "core/platform/ThemedIconProvider.h"

class MockQmlLogger : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int lastSubmittedTaskId READ lastSubmittedTaskId NOTIFY stateChanged)
    Q_PROPERTY(QString lastSubmittedDetails READ lastSubmittedDetails NOTIFY stateChanged)
    Q_PROPERTY(QString lastSubmittedAction READ lastSubmittedAction NOTIFY stateChanged)
    Q_PROPERTY(int lastNextTaskId READ lastNextTaskId NOTIFY stateChanged)
    Q_PROPERTY(QString lastClosedAction READ lastClosedAction NOTIFY stateChanged)
    Q_PROPERTY(QString lastNeedReviewReason READ lastNeedReviewReason NOTIFY stateChanged)
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(QString updateState READ updateState WRITE setUpdateState NOTIFY updateChanged)
    Q_PROPERTY(int updateProgress READ updateProgress WRITE setUpdateProgress NOTIFY updateChanged)
    Q_PROPERTY(QString availableUpdateVersion READ availableUpdateVersion WRITE setAvailableUpdateVersion NOTIFY updateChanged)
    Q_PROPERTY(int checkForUpdatesCalls READ checkForUpdatesCalls NOTIFY updateChanged)
    Q_PROPERTY(int restartToApplyUpdateCalls READ restartToApplyUpdateCalls NOTIFY updateChanged)
    Q_PROPERTY(int openReleasePageCalls READ openReleasePageCalls NOTIFY updateChanged)

public:
    explicit MockQmlLogger(QObject *parent = nullptr) : QObject(parent) {}

    int lastSubmittedTaskId() const { return m_lastTaskId; }
    QString lastSubmittedDetails() const { return m_lastDetails; }
    QString lastSubmittedAction() const { return m_lastAction; }
    int lastNextTaskId() const { return m_lastNextTaskId; }
    QString lastClosedAction() const { return m_lastClosedAction; }
    QString lastNeedReviewReason() const { return m_lastNeedReviewReason; }
    QString appVersion() const { return QStringLiteral("2.0.0.0"); }
    QString updateState() const { return m_updateState; }
    int updateProgress() const { return m_updateProgress; }
    QString availableUpdateVersion() const { return m_availableVersion; }
    int checkForUpdatesCalls() const { return m_checkCalls; }
    int restartToApplyUpdateCalls() const { return m_restartCalls; }
    int openReleasePageCalls() const { return m_openReleaseCalls; }

    void setUpdateState(const QString &state) { m_updateState = state; emit updateChanged(); }
    void setUpdateProgress(int progress) { m_updateProgress = progress; emit updateChanged(); }
    void setAvailableUpdateVersion(const QString &ver) { m_availableVersion = ver; emit updateChanged(); }

    Q_INVOKABLE void reset()
    {
        m_lastTaskId = -1;
        m_lastDetails.clear();
        m_lastAction.clear();
        m_lastNextTaskId = -1;
        m_lastClosedAction.clear();
        m_lastNeedReviewReason.clear();
        m_updateState = QStringLiteral("idle");
        m_updateProgress = 0;
        m_availableVersion.clear();
        m_checkCalls = 0;
        m_restartCalls = 0;
        m_openReleaseCalls = 0;
        emit stateChanged();
        emit updateChanged();
    }

    Q_INVOKABLE void checkForUpdates()
    {
        ++m_checkCalls;
        emit updateChanged();
    }

    Q_INVOKABLE void restartToApplyUpdate()
    {
        ++m_restartCalls;
        emit updateChanged();
    }

    Q_INVOKABLE void openUpdateReleasePage()
    {
        ++m_openReleaseCalls;
        emit updateChanged();
    }

    Q_INVOKABLE void refreshAll() {}

    Q_INVOKABLE void submitTaskDetails(int taskId, const QString &details, const QString &action, int nextTaskId = -1)
    {
        m_lastTaskId = taskId;
        m_lastDetails = details;
        m_lastAction = action;
        m_lastNextTaskId = nextTaskId;
        emit stateChanged();
        emit taskDetailsSubmissionSuccess();
    }

    Q_INVOKABLE void taskDetailsDialogClosed(const QString &action)
    {
        m_lastClosedAction = action;
        emit stateChanged();
    }

    Q_INVOKABLE void submitNeedReview(int taskId, const QString &reason)
    {
        m_lastTaskId = taskId;
        m_lastNeedReviewReason = reason;
        emit stateChanged();
    }

signals:
    void stateChanged();
    void updateChanged();
    void taskDetailsSubmissionSuccess();
    void taskDetailsSubmissionFailed(const QString &message);

private:
    int m_lastTaskId = -1;
    QString m_lastDetails;
    QString m_lastAction;
    int m_lastNextTaskId = -1;
    QString m_lastClosedAction;
    QString m_lastNeedReviewReason;
    QString m_updateState = QStringLiteral("idle");
    int m_updateProgress = 0;
    QString m_availableVersion;
    int m_checkCalls = 0;
    int m_restartCalls = 0;
    int m_openReleaseCalls = 0;
};

class QmlTestSetup : public QObject
{
    Q_OBJECT
public slots:
    void applicationAvailable()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("DeskmonUnitTests"));
        QCoreApplication::setOrganizationDomain(QStringLiteral("test.deskmon.local"));
        QCoreApplication::setApplicationName(QStringLiteral("DeskmonQmlUnitTests"));
    }

    void qmlEngineAvailable(QQmlEngine *engine)
    {
        engine->addImageProvider(QStringLiteral("icon"), new ThemedIconProvider);
        auto *mockLogger = new MockQmlLogger(engine);
        engine->rootContext()->setContextProperty(QStringLiteral("logger"), mockLogger);
    }
};

QUICK_TEST_MAIN_WITH_SETUP(DeskmonQmlTests, QmlTestSetup)
#include "test_qml_components.moc"
