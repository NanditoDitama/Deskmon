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

public:
    explicit MockQmlLogger(QObject *parent = nullptr) : QObject(parent) {}

    int lastSubmittedTaskId() const { return m_lastTaskId; }
    QString lastSubmittedDetails() const { return m_lastDetails; }
    QString lastSubmittedAction() const { return m_lastAction; }
    int lastNextTaskId() const { return m_lastNextTaskId; }
    QString lastClosedAction() const { return m_lastClosedAction; }
    QString lastNeedReviewReason() const { return m_lastNeedReviewReason; }

    Q_INVOKABLE void reset()
    {
        m_lastTaskId = -1;
        m_lastDetails.clear();
        m_lastAction.clear();
        m_lastNextTaskId = -1;
        m_lastClosedAction.clear();
        m_lastNeedReviewReason.clear();
        emit stateChanged();
    }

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
    void taskDetailsSubmissionSuccess();
    void taskDetailsSubmissionFailed(const QString &message);

private:
    int m_lastTaskId = -1;
    QString m_lastDetails;
    QString m_lastAction;
    int m_lastNextTaskId = -1;
    QString m_lastClosedAction;
    QString m_lastNeedReviewReason;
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
        engine->addImageProvider(QStringLiteral("themedicon"), new ThemedIconProvider);
        auto *mockLogger = new MockQmlLogger(engine);
        engine->rootContext()->setContextProperty(QStringLiteral("logger"), mockLogger);
    }
};

QUICK_TEST_MAIN_WITH_SETUP(DeskmonQmlTests, QmlTestSetup)
#include "test_qml_components.moc"
