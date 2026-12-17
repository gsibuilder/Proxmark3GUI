#ifndef GENAI_H
#define GENAI_H

#include <QObject>
#include <QString>
#include <QStringList>
#include <QList>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSettings>
#include <QTimer>

class GenAICopilot : public QObject
{
    Q_OBJECT
public:
    enum BackendType {
        BACKEND_BUILTIN = 0,
        BACKEND_OLLAMA = 1,
        BACKEND_OPENAI = 2,
        BACKEND_GEMINI = 3
    };

    enum ApprovalPolicy {
        APPROVAL_CONFIRM_WRITE = 0,
        APPROVAL_AUTO_ALL = 1,
        APPROVAL_CONFIRM_ALL = 2
    };

    explicit GenAICopilot(QObject *parent = nullptr);
    ~GenAICopilot();

    void loadSettings(QSettings *settings);
    void saveSettings(QSettings *settings);

    BackendType backendType() const { return m_backend; }
    void setBackendType(BackendType type) { m_backend = type; }

    QString endpointUrl() const { return m_endpoint; }
    void setEndpointUrl(const QString &url) { m_endpoint = url; }

    QString modelName() const { return m_model; }
    void setModelName(const QString &model) { m_model = model; }

    QString apiKey() const { return m_apiKey; }
    void setApiKey(const QString &key) { m_apiKey = key; }
    QString resolvedApiKey() const;

    bool agentMode() const { return m_agentMode; }
    void setAgentMode(bool enabled) { m_agentMode = enabled; }

    ApprovalPolicy approvalPolicy() const { return m_approvalPolicy; }
    void setApprovalPolicy(ApprovalPolicy policy) { m_approvalPolicy = policy; }

    int maxAgentSteps() const { return m_maxAgentSteps; }
    void setMaxAgentSteps(int steps);

    bool isAgentRunning() const { return m_agentRunning; }

    static bool isWriteOrRiskyCommand(const QString &command);
    static QString defaultEndpointFor(BackendType backend);
    static QString defaultModelFor(BackendType backend);

public slots:
    void ask(const QString &userQuery, const QString &terminalContext = "");
    void explainOutput(const QString &terminalContext);
    void testConnection();
    void fetchAvailableModels();
    void submitToolResult(const QString &callId, const QString &toolName, const QJsonObject &result);
    void stopAgent();
    void clearHistory();

signals:
    void responseReady(const QString &response, const QStringList &suggestedCommands);
    void thinking(const QString &statusMsg);
    void errorOccurred(const QString &error);
    void testConnectionResult(bool success, const QString &message);
    void availableModelsReady(const QStringList &models, const QString &error);
    void toolCallRequested(const QString &callId, const QString &toolName, const QJsonObject &arguments, bool requiresApproval);
    void toolResultSubmitted(const QString &callId, const QString &toolName, const QJsonObject &result);
    void userPromptSubmitted(const QString &query);
    void agentLog(const QString &message);
    void agentStateChanged(bool running);

private slots:
    void onNetworkReply(QNetworkReply *reply);
    void onRequestTimeout();

private:
    struct PendingToolCall {
        QString callId;
        QString name;
        QJsonObject args;
    };

    struct CollectedToolResult {
        QString callId;
        QString name;
        QJsonObject response;
    };

    BackendType m_backend;
    QString m_endpoint;
    QString m_model;
    QString m_apiKey;
    bool m_agentMode;
    ApprovalPolicy m_approvalPolicy;
    int m_maxAgentSteps;

    QNetworkAccessManager *m_netManager;
    QNetworkReply *m_activeReply;
    QTimer *m_requestTimer;

    bool m_isTestingConnection;
    bool m_agentRunning;
    bool m_aborted;
    int m_currentStep;
    int m_callCounter;

    QString m_pendingQuery;
    QString m_pendingContext;

    QJsonArray m_geminiHistory;
    QJsonArray m_openaiHistory;
    QList<PendingToolCall> m_pendingToolCalls;
    QList<CollectedToolResult> m_collectedToolResults;

    QString solveWithBuiltinEngine(const QString &query, const QString &terminalContext, QStringList &suggestedCommands);
    QString extractSuggestedCommands(const QString &text, QStringList &commands);

    void sendOllamaRequest(const QString &prompt, const QString &context);
    void sendOpenAIRequest(bool allowTools);
    void sendGeminiRequest(bool allowTools);

    void handleGeminiReply(const QJsonDocument &doc);
    void handleOpenAIReply(const QJsonDocument &doc);

    void dispatchNextToolCall();
    void finishAgentTurn(const QString &finalText);
    void setAgentRunning(bool running);
    bool shouldRequireApproval(const QString &toolName, const QJsonObject &args) const;

    QUrl buildGeminiUrl() const;
    QUrl buildGeminiModelsUrl() const;
    void handleModelsReply(QNetworkReply *reply, const QByteArray &rawData);
    QString buildAgentSystemPrompt() const;
    QJsonArray buildGeminiToolDeclarations() const;
    QJsonArray buildOpenAIToolDeclarations() const;
    QString extractApiErrorMessage(const QByteArray &rawData, const QString &fallback) const;
    void trimHistories();
};

#endif // GENAI_H
