#ifndef AGENTTAB_H
#define AGENTTAB_H

#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QComboBox>
#include <QCheckBox>
#include <QSpinBox>
#include <QLineEdit>
#include <QTextBrowser>
#include <QPlainTextEdit>
#include <QTreeWidget>
#include <QListWidget>
#include <QFrame>
#include <QSplitter>
#include <QSettings>
#include <QJsonObject>
#include <QMap>
#include "common/genai.h"

class AgentTab : public QWidget
{
    Q_OBJECT
public:
    explicit AgentTab(GenAICopilot *copilot, QSettings *settings, QWidget *parent = nullptr);
    ~AgentTab();

    void syncFromCopilot();
    void setPm3Connected(bool connected, const QString &info = "");
    void requestToolApproval(const QString &callId, const QString &toolName, const QJsonObject &arguments);
    void clearPendingApproval();
    bool hasPendingApproval() const { return !m_pendingApprovalCallId.isEmpty(); }
    QString pendingApprovalCallId() const { return m_pendingApprovalCallId; }
    void focusInput();

signals:
    void runPromptRequested(const QString &query, bool includeConsoleContext);
    void runPm3CommandRequested(const QString &command);
    void stopAgentRequested();
    void resetAgentRequested();
    void toolApprovalDecided(const QString &callId, bool approved);

public slots:
    void onUserPromptSubmitted(const QString &query);
    void onAgentLog(const QString &message);
    void onAgentStateChanged(bool running);
    void onThinking(const QString &statusMsg);
    void onResponseReady(const QString &response, const QStringList &suggestedCommands);
    void onErrorOccurred(const QString &error);
    void onToolCallRequested(const QString &callId, const QString &toolName, const QJsonObject &arguments, bool requiresApproval);
    void onToolResultSubmitted(const QString &callId, const QString &toolName, const QJsonObject &result);
    void onAvailableModelsReady(const QStringList &models, const QString &error);

private slots:
    void onSendClicked();
    void onClearChatClicked();
    void onExportTranscriptClicked();
    void onApproveClicked();
    void onDenyClicked();
    void onRunSuggestedClicked();
    void onCopySuggestedClicked();
    void onTraceSelectionChanged();
    void onQuickConfigChanged();
    void onRefreshModelsClicked();
    void onToggleKeyBarClicked();
    void onSaveQuickKeyClicked();
    void onTestQuickKeyClicked();

private:
    struct TraceEntry {
        QString callId;
        QString toolName;
        QJsonObject arguments;
        QJsonObject result;
        bool hasResult;
        QString status;
    };

    void setupUi();
    void appendChatCard(const QString &roleTitle, const QString &accentColor, const QString &bgColor, const QString &bodyHtml);
    void appendWelcomeBanner();
    void launchPlaybook(const QString &title, const QString &prompt);
    void updateStatusPill(const QString &text, const QString &colorHex);
    static QString renderMarkdownToHtml(const QString &markdown);

    GenAICopilot *m_copilot;
    QSettings *m_settings;
    bool m_syncingConfig;
    int m_traceCounter;
    QString m_pendingApprovalCallId;
    QString m_plainTranscript;
    QMap<QString, QTreeWidgetItem*> m_traceItems;
    QMap<QString, TraceEntry> m_traceData;

    // Top control bar
    QLabel *m_lblStatusPill;
    QLabel *m_lblPm3Badge;
    QComboBox *m_comboModel;
    QPushButton *m_btnRefreshModels;
    QPushButton *m_btnKeyToggle;
    QCheckBox *m_chkAgentMode;
    QComboBox *m_comboPolicy;
    QSpinBox *m_spinMaxSteps;
    QPushButton *m_btnStop;
    QPushButton *m_btnClear;
    QPushButton *m_btnExport;

    // In-tab Gemini API key quick-setup bar
    QFrame *m_keySetupBar;
    QLineEdit *m_editQuickApiKey;
    QPushButton *m_btnSaveQuickKey;
    QPushButton *m_btnTestQuickKey;
    QLabel *m_lblKeyStatus;

    // Inline approval banner
    QFrame *m_approvalBanner;
    QLabel *m_lblApprovalTitle;
    QLabel *m_lblApprovalCmd;
    QLabel *m_lblApprovalReason;
    QPushButton *m_btnApprove;
    QPushButton *m_btnDeny;

    // Chat pane
    QTextBrowser *m_chatView;
    QLineEdit *m_inputEdit;
    QCheckBox *m_chkAttachConsole;
    QPushButton *m_btnSend;

    // Right pane: tool trace & suggested commands
    QTreeWidget *m_traceTree;
    QPlainTextEdit *m_traceDetail;
    QListWidget *m_cmdList;
    QPushButton *m_btnRunCmd;
    QPushButton *m_btnCopyCmd;
};

#endif // AGENTTAB_H
