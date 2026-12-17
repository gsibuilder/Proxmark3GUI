#include "agenttab.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QScrollBar>
#include <QDateTime>
#include <QClipboard>
#include <QApplication>
#include <QFileDialog>
#include <QFile>
#include <QTextStream>
#include <QDir>
#include <QMessageBox>
#include <QRegularExpression>
#include <QJsonDocument>

AgentTab::AgentTab(GenAICopilot *copilot, QSettings *settings, QWidget *parent)
    : QWidget(parent),
      m_copilot(copilot),
      m_settings(settings),
      m_syncingConfig(false),
      m_traceCounter(0)
{
    setObjectName("agentTab");
    setupUi();
    syncFromCopilot();
    setPm3Connected(false);
    appendWelcomeBanner();

    if (m_copilot) {
        connect(m_copilot, &GenAICopilot::userPromptSubmitted, this, &AgentTab::onUserPromptSubmitted);
        connect(m_copilot, &GenAICopilot::agentLog, this, &AgentTab::onAgentLog);
        connect(m_copilot, &GenAICopilot::agentStateChanged, this, &AgentTab::onAgentStateChanged);
        connect(m_copilot, &GenAICopilot::thinking, this, &AgentTab::onThinking);
        connect(m_copilot, &GenAICopilot::responseReady, this, &AgentTab::onResponseReady);
        connect(m_copilot, &GenAICopilot::errorOccurred, this, &AgentTab::onErrorOccurred);
        connect(m_copilot, &GenAICopilot::toolCallRequested, this, &AgentTab::onToolCallRequested);
        connect(m_copilot, &GenAICopilot::toolResultSubmitted, this, &AgentTab::onToolResultSubmitted);
        connect(m_copilot, &GenAICopilot::availableModelsReady, this, &AgentTab::onAvailableModelsReady);
    }
}

AgentTab::~AgentTab()
{
}

void AgentTab::setupUi()
{
    QVBoxLayout *rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(8);

    // 1. Top Control Bar
    QFrame *topBar = new QFrame(this);
    topBar->setStyleSheet("QFrame { background-color: #14151c; border: 1px solid #282a36; border-radius: 6px; }");
    QHBoxLayout *topLayout = new QHBoxLayout(topBar);
    topLayout->setContentsMargins(10, 6, 10, 6);
    topLayout->setSpacing(8);

    QLabel *lblTitle = new QLabel(tr("<b>🤖 Gemini Agent</b>"), topBar);
    lblTitle->setStyleSheet("color: #e040fb; font-size: 11pt; border: none;");
    topLayout->addWidget(lblTitle);

    m_lblStatusPill = new QLabel(tr("● Idle"), topBar);
    m_lblStatusPill->setStyleSheet("color: #00e676; font-weight: bold; padding: 2px 8px; background: #1e2a24; border: 1px solid #00e676; border-radius: 10px;");
    topLayout->addWidget(m_lblStatusPill);

    m_lblPm3Badge = new QLabel(tr("PM3: Disconnected"), topBar);
    m_lblPm3Badge->setStyleSheet("color: #ff8a80; font-weight: 600; padding: 2px 8px; background: #261a1d; border: 1px solid #5c2a30; border-radius: 10px;");
    topLayout->addWidget(m_lblPm3Badge);

    topLayout->addSpacing(4);

    QLabel *lblModel = new QLabel(tr("Model:"), topBar);
    lblModel->setStyleSheet("color: #9e9fb0; border: none;");
    topLayout->addWidget(lblModel);

    m_comboModel = new QComboBox(topBar);
    m_comboModel->setEditable(true);
    m_comboModel->addItems(QStringList()
        << "gemini-2.5-flash"
        << "gemini-2.5-pro"
        << "gemini-2.0-flash"
        << "gpt-4o-mini"
        << "llama3.2");
    m_comboModel->setMinimumWidth(145);
    connect(m_comboModel, &QComboBox::currentTextChanged, this, &AgentTab::onQuickConfigChanged);
    topLayout->addWidget(m_comboModel);

    m_btnRefreshModels = new QPushButton(tr("🔄"), topBar);
    m_btnRefreshModels->setMaximumWidth(32);
    m_btnRefreshModels->setToolTip(tr("Fetch live models from Gemini / active API backend"));
    connect(m_btnRefreshModels, &QPushButton::clicked, this, &AgentTab::onRefreshModelsClicked);
    topLayout->addWidget(m_btnRefreshModels);

    m_btnKeyToggle = new QPushButton(tr("🔑 Key"), topBar);
    m_btnKeyToggle->setToolTip(tr("Show/hide quick Gemini API Key setup bar"));
    connect(m_btnKeyToggle, &QPushButton::clicked, this, &AgentTab::onToggleKeyBarClicked);
    topLayout->addWidget(m_btnKeyToggle);

    m_chkAgentMode = new QCheckBox(tr("Agentic"), topBar);
    m_chkAgentMode->setToolTip(tr("Allow Gemini to autonomously invoke Proxmark3 & GUI tools"));
    m_chkAgentMode->setStyleSheet("border: none;");
    connect(m_chkAgentMode, &QCheckBox::toggled, this, &AgentTab::onQuickConfigChanged);
    topLayout->addWidget(m_chkAgentMode);

    m_comboPolicy = new QComboBox(topBar);
    m_comboPolicy->addItem(tr("Confirm Writes"), static_cast<int>(GenAICopilot::APPROVAL_CONFIRM_WRITE));
    m_comboPolicy->addItem(tr("Full Auto"), static_cast<int>(GenAICopilot::APPROVAL_AUTO_ALL));
    m_comboPolicy->addItem(tr("Confirm All"), static_cast<int>(GenAICopilot::APPROVAL_CONFIRM_ALL));
    m_comboPolicy->setToolTip(tr("Command execution approval policy"));
    connect(m_comboPolicy, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &AgentTab::onQuickConfigChanged);
    topLayout->addWidget(m_comboPolicy);

    QLabel *lblSteps = new QLabel(tr("Steps:"), topBar);
    lblSteps->setStyleSheet("color: #9e9fb0; border: none;");
    topLayout->addWidget(lblSteps);

    m_spinMaxSteps = new QSpinBox(topBar);
    m_spinMaxSteps->setRange(1, 25);
    m_spinMaxSteps->setValue(8);
    m_spinMaxSteps->setMaximumWidth(56);
    m_spinMaxSteps->setToolTip(tr("Maximum autonomous tool-calling iterations"));
    connect(m_spinMaxSteps, QOverload<int>::of(&QSpinBox::valueChanged), this, &AgentTab::onQuickConfigChanged);
    topLayout->addWidget(m_spinMaxSteps);

    topLayout->addStretch(1);

    m_btnStop = new QPushButton(tr("⏹ Stop"), topBar);
    m_btnStop->setEnabled(false);
    m_btnStop->setStyleSheet(
        "QPushButton { background-color: #7f1d1d; border: 1px solid #ef4444; color: #ffffff; font-weight: bold; padding: 4px 10px; }"
        "QPushButton:disabled { background-color: #252630; border: 1px solid #353745; color: #6c6e7e; }"
    );
    connect(m_btnStop, &QPushButton::clicked, this, &AgentTab::stopAgentRequested);
    topLayout->addWidget(m_btnStop);

    m_btnClear = new QPushButton(tr("🧹 Clear"), topBar);
    m_btnClear->setToolTip(tr("Clear chat display, tool trace, and Gemini conversation memory"));
    connect(m_btnClear, &QPushButton::clicked, this, &AgentTab::onClearChatClicked);
    topLayout->addWidget(m_btnClear);

    m_btnExport = new QPushButton(tr("💾 Export"), topBar);
    m_btnExport->setToolTip(tr("Export agent session transcript to a file"));
    connect(m_btnExport, &QPushButton::clicked, this, &AgentTab::onExportTranscriptClicked);
    topLayout->addWidget(m_btnExport);

    rootLayout->addWidget(topBar);

    // 1b. In-Tab Gemini API Key Quick-Setup Bar
    m_keySetupBar = new QFrame(this);
    m_keySetupBar->setStyleSheet("QFrame { background-color: #191728; border: 1px solid #5e35b1; border-radius: 6px; }");
    QHBoxLayout *keyLayout = new QHBoxLayout(m_keySetupBar);
    keyLayout->setContentsMargins(10, 6, 10, 6);
    keyLayout->setSpacing(8);

    QLabel *lblKeyTitle = new QLabel(tr("<b>🔑 Gemini API Key:</b>"), m_keySetupBar);
    lblKeyTitle->setStyleSheet("color: #ce93d8; border: none;");
    keyLayout->addWidget(lblKeyTitle);

    m_editQuickApiKey = new QLineEdit(m_keySetupBar);
    m_editQuickApiKey->setEchoMode(QLineEdit::Password);
    m_editQuickApiKey->setPlaceholderText(tr("Paste Gemini API key (AIza...) or leave blank to use GEMINI_API_KEY env var"));
    connect(m_editQuickApiKey, &QLineEdit::returnPressed, this, &AgentTab::onSaveQuickKeyClicked);
    keyLayout->addWidget(m_editQuickApiKey, 1);

    m_btnSaveQuickKey = new QPushButton(tr("💾 Activate Gemini Agent"), m_keySetupBar);
    m_btnSaveQuickKey->setStyleSheet("background-color: #4a148c; border: 1px solid #aa00ff; color: #ffffff; font-weight: bold; padding: 4px 10px;");
    connect(m_btnSaveQuickKey, &QPushButton::clicked, this, &AgentTab::onSaveQuickKeyClicked);
    keyLayout->addWidget(m_btnSaveQuickKey);

    m_btnTestQuickKey = new QPushButton(tr("⚡ Test"), m_keySetupBar);
    connect(m_btnTestQuickKey, &QPushButton::clicked, this, &AgentTab::onTestQuickKeyClicked);
    keyLayout->addWidget(m_btnTestQuickKey);

    m_lblKeyStatus = new QLabel("", m_keySetupBar);
    m_lblKeyStatus->setStyleSheet("color: #9e9fb0; font-size: 9pt; border: none;");
    keyLayout->addWidget(m_lblKeyStatus);

    rootLayout->addWidget(m_keySetupBar);

    // 2. Autonomous Playbooks Strip
    QFrame *playbookBar = new QFrame(this);
    playbookBar->setStyleSheet("QFrame { background-color: #181922; border: 1px solid #262836; border-radius: 6px; }");
    QHBoxLayout *pbLayout = new QHBoxLayout(playbookBar);
    pbLayout->setContentsMargins(10, 5, 10, 5);
    pbLayout->setSpacing(6);

    QLabel *lblPb = new QLabel(tr("<b>Playbooks:</b>"), playbookBar);
    lblPb->setStyleSheet("color: #00e5ff; border: none;");
    pbLayout->addWidget(lblPb);

    auto addPlaybookBtn = [&](const QString &label, const QString &tip, const QString &prompt) {
        QPushButton *btn = new QPushButton(label, playbookBar);
        btn->setToolTip(tip);
        btn->setStyleSheet(
            "QPushButton { background-color: #222434; border: 1px solid #393d56; color: #e6e7f2; padding: 4px 9px; font-size: 9pt; }"
            "QPushButton:hover { background-color: #2d3048; border-color: #aa00ff; color: #ffffff; }"
        );
        connect(btn, &QPushButton::clicked, this, [this, label, prompt]() {
            launchPlaybook(label, prompt);
        });
        pbLayout->addWidget(btn);
    };

    addPlaybookBtn(
        tr("🔍 Full Card Recon"),
        tr("Check PM3 status, run HF & LF search, identify tag & vulnerabilities"),
        "Run a full card reconnaissance: check Proxmark3 status with `get_pm3_status`, run `hf search` and `lf search` to identify whatever tag or card is on the antenna, report UID/ATQA/SAK/protocol details, highlight known security weaknesses, and recommend next commands.");

    addPlaybookBtn(
        tr("📡 Antenna Health"),
        tr("Run hw status, hw version, and hw tune to inspect coil resonance"),
        "Run a hardware and antenna health diagnostic using `hw status`, `hw version`, and `hw tune`, plus `get_lf_config_state`. Report firmware info, LF/HF peak voltages, LF frequency settings, and whether either antenna appears detuned or loaded.");

    addPlaybookBtn(
        tr("💳 EMV Audit"),
        tr("Inspect EMV Smartcard tab state, TLV tree, or run live contactless scan"),
        "Check `get_emv_card_state` to inspect any loaded EMV card and its TLV tree. If no card is loaded and Proxmark3 is connected, run `emv_action` (`scan_live`) or `hf emv scan`, then summarize detected AIDs, masked card metadata, cryptogram fields, and safe next steps.");

    addPlaybookBtn(
        tr("🗝️ Mifare Audit"),
        tr("Inspect Mifare tab keys/data, identify chip & PRNG, and guide key recovery"),
        "Inspect the Mifare tab with `get_mifare_state`, switch to the Mifare tab, and if Proxmark3 is connected run `hf mf info` (and `hf 14a info` if needed). Report card size, UID, populated keys, PRNG/backdoor status, and propose the best key recovery workflow.");

    addPlaybookBtn(
        tr("🏷️ LF / T55xx Recon"),
        tr("Read LF/T55xx config, scan 125 kHz tag, and prepare T55xx clone fields"),
        "Check `get_lf_config_state`, switch to the T55xx tab, and if connected run `lf search` and `lf t55xx detect`. If an EM410x ID is found, pre-fill it in the T55xx tab using `set_lf_t55xx_ui` (UI only) and provide exact cloning commands.");

    addPlaybookBtn(
        tr("📂 Inspect Dumps"),
        tr("List files in the PM3 working directory and inspect the latest dump"),
        "List files in the Proxmark3 working directory using `list_workspace_files`, then inspect the most recent dump, key, or JSON file with `read_dump_file_info` and summarize its contents.");

    pbLayout->addStretch(1);
    rootLayout->addWidget(playbookBar);

    // 3. Inline Approval Banner (hidden until a risky command awaits approval)
    m_approvalBanner = new QFrame(this);
    m_approvalBanner->setVisible(false);
    m_approvalBanner->setStyleSheet(
        "QFrame { background-color: #2b1d12; border: 2px solid #ff9100; border-radius: 6px; }"
    );
    QHBoxLayout *appLayout = new QHBoxLayout(m_approvalBanner);
    appLayout->setContentsMargins(12, 8, 12, 8);
    appLayout->setSpacing(10);

    QVBoxLayout *appTextLayout = new QVBoxLayout();
    appTextLayout->setSpacing(3);
    m_lblApprovalTitle = new QLabel(tr("⚠️ Approval Required — Write / Attack Command"), m_approvalBanner);
    m_lblApprovalTitle->setStyleSheet("color: #ffd180; font-weight: bold; font-size: 10pt; border: none;");
    m_lblApprovalCmd = new QLabel("", m_approvalBanner);
    m_lblApprovalCmd->setStyleSheet("color: #ffffff; font-family: 'DejaVu Sans Mono', 'Consolas', monospace; font-size: 10pt; background: #1a120b; padding: 3px 6px; border-radius: 4px; border: 1px solid #5c3a1a;");
    m_lblApprovalCmd->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_lblApprovalReason = new QLabel("", m_approvalBanner);
    m_lblApprovalReason->setStyleSheet("color: #ffcc80; font-size: 9pt; border: none;");
    m_lblApprovalReason->setWordWrap(true);
    appTextLayout->addWidget(m_lblApprovalTitle);
    appTextLayout->addWidget(m_lblApprovalCmd);
    appTextLayout->addWidget(m_lblApprovalReason);
    appLayout->addLayout(appTextLayout, 1);

    m_btnApprove = new QPushButton(tr("✓ Approve & Run"), m_approvalBanner);
    m_btnApprove->setStyleSheet("background-color: #1b5e20; border: 1px solid #00e676; color: #ffffff; font-weight: bold; padding: 6px 14px;");
    connect(m_btnApprove, &QPushButton::clicked, this, &AgentTab::onApproveClicked);
    appLayout->addWidget(m_btnApprove);

    m_btnDeny = new QPushButton(tr("✕ Deny"), m_approvalBanner);
    m_btnDeny->setStyleSheet("background-color: #7f1d1d; border: 1px solid #ff5252; color: #ffffff; font-weight: bold; padding: 6px 14px;");
    connect(m_btnDeny, &QPushButton::clicked, this, &AgentTab::onDenyClicked);
    appLayout->addWidget(m_btnDeny);

    rootLayout->addWidget(m_approvalBanner);

    // 4. Main Horizontal Split: Chat (Left) + Tool Trace & Commands (Right)
    QSplitter *mainSplit = new QSplitter(Qt::Horizontal, this);
    mainSplit->setChildrenCollapsible(false);

    // --- Left Pane: Chat ---
    QWidget *leftPane = new QWidget(mainSplit);
    QVBoxLayout *leftLayout = new QVBoxLayout(leftPane);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(6);

    m_chatView = new QTextBrowser(leftPane);
    m_chatView->setOpenExternalLinks(false);
    m_chatView->setStyleSheet(
        "QTextBrowser { background-color: #111218; color: #e6e7f0; border: 1px solid #262836; border-radius: 6px; padding: 8px; }"
    );
    leftLayout->addWidget(m_chatView, 1);

    QHBoxLayout *inputRow = new QHBoxLayout();
    inputRow->setSpacing(6);

    m_inputEdit = new QLineEdit(leftPane);
    m_inputEdit->setPlaceholderText(tr("Ask Gemini Agent anything or give a multi-step RFID task (Enter to send)..."));
    m_inputEdit->setMinimumHeight(32);
    connect(m_inputEdit, &QLineEdit::returnPressed, this, &AgentTab::onSendClicked);
    inputRow->addWidget(m_inputEdit, 1);

    m_chkAttachConsole = new QCheckBox(tr("Attach Console"), leftPane);
    m_chkAttachConsole->setChecked(true);
    m_chkAttachConsole->setToolTip(tr("Include the latest Proxmark3 console output as context"));
    inputRow->addWidget(m_chkAttachConsole);

    m_btnSend = new QPushButton(tr("Send ↵"), leftPane);
    m_btnSend->setMinimumHeight(32);
    m_btnSend->setStyleSheet(
        "QPushButton { background-color: #5e17eb; border: 1px solid #b388ff; color: #ffffff; font-weight: bold; padding: 4px 16px; }"
        "QPushButton:hover { background-color: #7c3aed; }"
    );
    connect(m_btnSend, &QPushButton::clicked, this, &AgentTab::onSendClicked);
    inputRow->addWidget(m_btnSend);

    leftLayout->addLayout(inputRow);
    mainSplit->addWidget(leftPane);

    // --- Right Pane: Tool Execution Trace + Detail + Suggested Commands ---
    QSplitter *rightSplit = new QSplitter(Qt::Vertical, mainSplit);
    rightSplit->setChildrenCollapsible(false);

    // Top-right: Live Tool Trace
    QGroupBox *traceBox = new QGroupBox(tr("⚙️ Live Tool Execution Trace"), rightSplit);
    QVBoxLayout *traceLayout = new QVBoxLayout(traceBox);
    traceLayout->setSpacing(6);

    m_traceTree = new QTreeWidget(traceBox);
    m_traceTree->setColumnCount(4);
    m_traceTree->setHeaderLabels(QStringList() << tr("#") << tr("Tool") << tr("Target / Args") << tr("Status"));
    m_traceTree->setRootIsDecorated(false);
    m_traceTree->setAlternatingRowColors(true);
    m_traceTree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_traceTree->header()->setStretchLastSection(false);
    m_traceTree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_traceTree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_traceTree->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_traceTree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    connect(m_traceTree, &QTreeWidget::itemSelectionChanged, this, &AgentTab::onTraceSelectionChanged);
    traceLayout->addWidget(m_traceTree, 2);

    m_traceDetail = new QPlainTextEdit(traceBox);
    m_traceDetail->setReadOnly(true);
    m_traceDetail->setPlaceholderText(tr("Click any tool call above to inspect its arguments and captured Proxmark3 output..."));
    m_traceDetail->setStyleSheet(
        "QPlainTextEdit { background-color: #0e0f14; color: #cfd8dc; border: 1px solid #252734; border-radius: 4px; "
        "font-family: 'DejaVu Sans Mono', 'Consolas', monospace; font-size: 9pt; }"
    );
    traceLayout->addWidget(m_traceDetail, 2);

    rightSplit->addWidget(traceBox);

    // Bottom-right: Suggested Commands
    QGroupBox *cmdBox = new QGroupBox(tr("💡 Suggested PM3 Commands"), rightSplit);
    QVBoxLayout *cmdLayout = new QVBoxLayout(cmdBox);
    cmdLayout->setSpacing(6);

    m_cmdList = new QListWidget(cmdBox);
    m_cmdList->setStyleSheet(
        "QListWidget { background-color: #0e0f14; color: #00e5ff; border: 1px solid #252734; border-radius: 4px; "
        "font-family: 'DejaVu Sans Mono', 'Consolas', monospace; font-size: 9pt; }"
    );
    connect(m_cmdList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (item) {
            emit runPm3CommandRequested(item->text());
        }
    });
    cmdLayout->addWidget(m_cmdList, 1);

    QHBoxLayout *cmdBtnRow = new QHBoxLayout();
    m_btnRunCmd = new QPushButton(tr("▶ Run Selected"), cmdBox);
    m_btnRunCmd->setStyleSheet("background-color: #005b73; border: 1px solid #00e5ff; color: #ffffff; font-weight: bold;");
    connect(m_btnRunCmd, &QPushButton::clicked, this, &AgentTab::onRunSuggestedClicked);
    m_btnCopyCmd = new QPushButton(tr("📋 Copy"), cmdBox);
    connect(m_btnCopyCmd, &QPushButton::clicked, this, &AgentTab::onCopySuggestedClicked);
    cmdBtnRow->addWidget(m_btnRunCmd);
    cmdBtnRow->addWidget(m_btnCopyCmd);
    cmdBtnRow->addStretch(1);
    cmdLayout->addLayout(cmdBtnRow);

    rightSplit->addWidget(cmdBox);
    rightSplit->setStretchFactor(0, 68);
    rightSplit->setStretchFactor(1, 32);

    mainSplit->addWidget(rightSplit);
    mainSplit->setStretchFactor(0, 62);
    mainSplit->setStretchFactor(1, 38);

    rootLayout->addWidget(mainSplit, 1);
}

void AgentTab::syncFromCopilot()
{
    if (!m_copilot) return;
    m_syncingConfig = true;

    QString model = m_copilot->modelName().trimmed();
    if (!model.isEmpty()) {
        int idx = m_comboModel->findText(model);
        if (idx >= 0) {
            m_comboModel->setCurrentIndex(idx);
        } else {
            m_comboModel->setEditText(model);
        }
    }

    m_chkAgentMode->setChecked(m_copilot->agentMode());

    int polIdx = m_comboPolicy->findData(static_cast<int>(m_copilot->approvalPolicy()));
    if (polIdx >= 0) {
        m_comboPolicy->setCurrentIndex(polIdx);
    }

    m_spinMaxSteps->setValue(m_copilot->maxAgentSteps());

    bool supportsAgent = (m_copilot->backendType() == GenAICopilot::BACKEND_GEMINI ||
                          m_copilot->backendType() == GenAICopilot::BACKEND_OPENAI);
    m_chkAgentMode->setEnabled(supportsAgent);
    m_comboPolicy->setEnabled(supportsAgent && m_copilot->agentMode());
    m_spinMaxSteps->setEnabled(supportsAgent && m_copilot->agentMode());

    if (m_editQuickApiKey) {
        m_editQuickApiKey->setText(m_copilot->apiKey());
    }
    bool hasKey = !m_copilot->resolvedApiKey().isEmpty();
    bool hasEnvKey = !QString::fromUtf8(qgetenv("GEMINI_API_KEY")).trimmed().isEmpty();
    if (m_lblKeyStatus) {
        if (m_copilot->backendType() == GenAICopilot::BACKEND_GEMINI && hasKey) {
            m_lblKeyStatus->setText(m_copilot->apiKey().isEmpty() && hasEnvKey
                ? tr("✓ Using GEMINI_API_KEY env")
                : tr("✓ Gemini Ready"));
            m_lblKeyStatus->setStyleSheet("color: #00e676; font-size: 9pt; border: none;");
        } else {
            m_lblKeyStatus->setText(tr("Enter key to activate Gemini"));
            m_lblKeyStatus->setStyleSheet("color: #ffab40; font-size: 9pt; border: none;");
        }
    }
    if (m_keySetupBar) {
        bool showSetup = (m_copilot->backendType() != GenAICopilot::BACKEND_GEMINI) || !hasKey;
        m_keySetupBar->setVisible(showSetup);
    }

    m_syncingConfig = false;
}

void AgentTab::onQuickConfigChanged()
{
    if (m_syncingConfig || !m_copilot) return;

    QString model = m_comboModel->currentText().trimmed();
    if (!model.isEmpty()) {
        m_copilot->setModelName(model);
    }
    m_copilot->setAgentMode(m_chkAgentMode->isChecked());
    m_copilot->setApprovalPolicy(static_cast<GenAICopilot::ApprovalPolicy>(m_comboPolicy->currentData().toInt()));
    m_copilot->setMaxAgentSteps(m_spinMaxSteps->value());

    bool supportsAgent = (m_copilot->backendType() == GenAICopilot::BACKEND_GEMINI ||
                          m_copilot->backendType() == GenAICopilot::BACKEND_OPENAI);
    m_comboPolicy->setEnabled(supportsAgent && m_chkAgentMode->isChecked());
    m_spinMaxSteps->setEnabled(supportsAgent && m_chkAgentMode->isChecked());

    if (m_settings) {
        m_copilot->saveSettings(m_settings);
    }
}

void AgentTab::onRefreshModelsClicked()
{
    if (!m_copilot) return;
    m_btnRefreshModels->setEnabled(false);
    m_btnRefreshModels->setText("...");
    m_copilot->fetchAvailableModels();
}

void AgentTab::onAvailableModelsReady(const QStringList &models, const QString &error)
{
    m_btnRefreshModels->setEnabled(true);
    m_btnRefreshModels->setText(tr("🔄"));

    if (!error.isEmpty()) {
        appendChatCard(tr("⚠️ Model Discovery"), "#ffab40", "#241d15", error.toHtmlEscaped());
        return;
    }

    if (models.isEmpty()) {
        appendChatCard(tr("ℹ️ Model Discovery"), "#40c4ff", "#15202b", tr("No compatible models returned by the endpoint."));
        return;
    }

    m_syncingConfig = true;
    QString current = m_comboModel->currentText().trimmed();
    m_comboModel->clear();
    m_comboModel->addItems(models);
    int idx = m_comboModel->findText(current);
    if (idx >= 0) {
        m_comboModel->setCurrentIndex(idx);
    } else if (!current.isEmpty()) {
        m_comboModel->setEditText(current);
    }
    m_syncingConfig = false;

    appendChatCard(
        tr("✓ Live Models Loaded"),
        "#00e676",
        "#15241c",
        tr("Discovered <b>%1</b> compatible models from the API.").arg(models.size()));
}

void AgentTab::onToggleKeyBarClicked()
{
    if (m_keySetupBar) {
        m_keySetupBar->setVisible(!m_keySetupBar->isVisible());
    }
}

void AgentTab::onSaveQuickKeyClicked()
{
    if (!m_copilot) return;
    QString key = m_editQuickApiKey->text().trimmed();
    m_copilot->setBackendType(GenAICopilot::BACKEND_GEMINI);
    if (m_copilot->endpointUrl().isEmpty() || !m_copilot->endpointUrl().contains("googleapis.com")) {
        m_copilot->setEndpointUrl(GenAICopilot::defaultEndpointFor(GenAICopilot::BACKEND_GEMINI));
    }
    QString currentModel = m_comboModel->currentText().trimmed();
    if (currentModel.isEmpty() || !currentModel.startsWith("gemini")) {
        m_copilot->setModelName(GenAICopilot::defaultModelFor(GenAICopilot::BACKEND_GEMINI));
    } else {
        m_copilot->setModelName(currentModel);
    }
    m_copilot->setApiKey(key);
    m_copilot->setAgentMode(true);
    if (m_settings) {
        m_copilot->saveSettings(m_settings);
    }
    syncFromCopilot();

    if (!m_copilot->resolvedApiKey().isEmpty()) {
        appendChatCard(
            tr("✓ Gemini Agent Activated"),
            "#00e676",
            "#15241c",
            tr("Switched to <b>Google Gemini (Native Agentic API)</b> using model <code>%1</code>. Fetching live models...")
                .arg(m_copilot->modelName().toHtmlEscaped()));
        onRefreshModelsClicked();
    } else {
        appendChatCard(
            tr("⚠️ Gemini API Key Empty"),
            "#ffab40",
            "#241d15",
            tr("Paste your Gemini API key above or set the <code>GEMINI_API_KEY</code> environment variable."));
    }
}

void AgentTab::onTestQuickKeyClicked()
{
    if (!m_copilot) return;
    m_copilot->setBackendType(GenAICopilot::BACKEND_GEMINI);
    if (m_copilot->endpointUrl().isEmpty() || !m_copilot->endpointUrl().contains("googleapis.com")) {
        m_copilot->setEndpointUrl(GenAICopilot::defaultEndpointFor(GenAICopilot::BACKEND_GEMINI));
    }
    m_copilot->setApiKey(m_editQuickApiKey->text().trimmed());
    m_copilot->testConnection();
}

void AgentTab::setPm3Connected(bool connected, const QString &info)
{
    if (connected) {
        QString label = info.trimmed().isEmpty()
            ? tr("PM3: Connected")
            : tr("PM3: Connected (%1)").arg(info.trimmed().left(24));
        m_lblPm3Badge->setText(label);
        m_lblPm3Badge->setStyleSheet("color: #00e676; font-weight: 600; padding: 2px 8px; background: #152b1e; border: 1px solid #00c853; border-radius: 10px;");
    } else {
        m_lblPm3Badge->setText(tr("PM3: Disconnected"));
        m_lblPm3Badge->setStyleSheet("color: #ff8a80; font-weight: 600; padding: 2px 8px; background: #261a1d; border: 1px solid #5c2a30; border-radius: 10px;");
    }
}

void AgentTab::updateStatusPill(const QString &text, const QString &colorHex)
{
    m_lblStatusPill->setText(text);
    m_lblStatusPill->setStyleSheet(
        QString("color: %1; font-weight: bold; padding: 2px 8px; background: #1d1e28; border: 1px solid %1; border-radius: 10px;")
            .arg(colorHex));
}

void AgentTab::appendWelcomeBanner()
{
    QString keyHint = (m_copilot && m_copilot->backendType() == GenAICopilot::BACKEND_GEMINI && m_copilot->resolvedApiKey().isEmpty())
        ? tr("<br><span style='color:#ffab40;'>⚠️ No Gemini API key configured yet — set one in <b>Settings → Gemini Agent</b> or export <code>GEMINI_API_KEY</code>.</span>")
        : tr("<br><span style='color:#00e676;'>✓ Ready for autonomous tool-calling & Proxmark3 diagnostics.</span>");

    QString html = tr(
        "Use a <b>Playbook</b> above or enter any RFID/NFC/EMV task below. "
        "Gemini can inspect PM3 status, run read-only scans automatically, read dump files, switch tabs, "
        "and request inline approval before write/clone/attack commands.%1"
    ).arg(keyHint);

    appendChatCard(tr("🤖 Gemini Agent Workspace"), "#e040fb", "#191826", html);
}

void AgentTab::appendChatCard(const QString &roleTitle, const QString &accentColor, const QString &bgColor, const QString &bodyHtml)
{
    QString ts = QDateTime::currentDateTime().toString("HH:mm:ss");
    QString block = QString(
        "<div style='margin: 6px 2px 10px 2px; padding: 8px 10px; background-color: %1; "
        "border-left: 3px solid %2; border-radius: 4px;'>"
        "<div style='margin-bottom: 4px;'>"
        "<span style='color: %2; font-weight: bold; font-size: 9.5pt;'>%3</span>"
        "<span style='color: #6c6e80; font-size: 8.5pt;'> &nbsp; %4</span>"
        "</div>"
        "<div style='color: #e6e7f0; font-size: 9.5pt; line-height: 1.4;'>%5</div>"
        "</div>"
    ).arg(bgColor, accentColor, roleTitle.toHtmlEscaped(), ts, bodyHtml);

    m_chatView->append(block);
    QScrollBar *sb = m_chatView->verticalScrollBar();
    if (sb) {
        sb->setValue(sb->maximum());
    }
}

QString AgentTab::renderMarkdownToHtml(const QString &markdown)
{
    QStringList lines = markdown.split('\n');
    QString out;
    bool inCodeBlock = false;
    QString codeBuf;

    auto formatInline = [](const QString &raw) -> QString {
        QString s = raw.toHtmlEscaped();
        static QRegularExpression codeSpan("`([^`]+)`");
        s.replace(codeSpan, "<code style='background:#222436; color:#64ffda; padding:1px 4px;'>\\1</code>");
        static QRegularExpression boldSpan("\\*\\*([^*]+)\\*\\*");
        s.replace(boldSpan, "<b style='color:#ffffff;'>\\1</b>");
        return s;
    };

    for (const QString &line : lines) {
        QString trimmed = line.trimmed();
        if (trimmed.startsWith("```")) {
            if (!inCodeBlock) {
                inCodeBlock = true;
                codeBuf.clear();
            } else {
                inCodeBlock = false;
                out += QString(
                    "<pre style='background:#0c0d12; color:#64ffda; padding:6px 8px; margin:4px 0; "
                    "border:1px solid #26293a; font-family:DejaVu Sans Mono,Consolas,monospace; font-size:9pt;'>%1</pre>"
                ).arg(codeBuf.toHtmlEscaped());
            }
            continue;
        }

        if (inCodeBlock) {
            if (!codeBuf.isEmpty()) codeBuf += "\n";
            codeBuf += line;
            continue;
        }

        if (trimmed.startsWith("### ")) {
            out += QString("<div style='color:#ffd54f; font-weight:bold; font-size:10pt; margin-top:6px;'>%1</div>")
                .arg(formatInline(trimmed.mid(4)));
        } else if (trimmed.startsWith("## ")) {
            out += QString("<div style='color:#00e5ff; font-weight:bold; font-size:10.5pt; margin-top:6px;'>%1</div>")
                .arg(formatInline(trimmed.mid(3)));
        } else if (trimmed.startsWith("- ") || trimmed.startsWith("* ")) {
            out += QString("<div style='margin-left:10px;'>• %1</div>").arg(formatInline(trimmed.mid(2)));
        } else if (trimmed.isEmpty()) {
            out += "<div style='height:4px;'></div>";
        } else {
            out += QString("<div>%1</div>").arg(formatInline(line));
        }
    }

    if (inCodeBlock && !codeBuf.isEmpty()) {
        out += QString(
            "<pre style='background:#0c0d12; color:#64ffda; padding:6px 8px; margin:4px 0; "
            "border:1px solid #26293a; font-family:DejaVu Sans Mono,Consolas,monospace; font-size:9pt;'>%1</pre>"
        ).arg(codeBuf.toHtmlEscaped());
    }

    return out;
}

void AgentTab::launchPlaybook(const QString &title, const QString &prompt)
{
    m_plainTranscript += QString("\n[Playbook] %1\n").arg(title);
    emit runPromptRequested(prompt, m_chkAttachConsole->isChecked());
}

void AgentTab::focusInput()
{
    if (m_inputEdit) {
        m_inputEdit->setFocus();
        m_inputEdit->selectAll();
    }
}

void AgentTab::onSendClicked()
{
    QString query = m_inputEdit->text().trimmed();
    if (query.isEmpty()) return;

    m_inputEdit->clear();
    if (query.compare("/reset", Qt::CaseInsensitive) == 0) {
        onClearChatClicked();
        return;
    }
    if (query.compare("/stop", Qt::CaseInsensitive) == 0) {
        emit stopAgentRequested();
        return;
    }

    emit runPromptRequested(query, m_chkAttachConsole->isChecked());
}

void AgentTab::onClearChatClicked()
{
    clearPendingApproval();
    m_chatView->clear();
    m_traceTree->clear();
    m_traceDetail->clear();
    m_cmdList->clear();
    m_traceItems.clear();
    m_traceData.clear();
    m_traceCounter = 0;
    m_plainTranscript.clear();
    emit resetAgentRequested();
    appendWelcomeBanner();
}

void AgentTab::onExportTranscriptClicked()
{
    QString fileName = QFileDialog::getSaveFileName(
        this,
        tr("Export Gemini Agent Transcript"),
        QDir::currentPath() + "/gemini_agent_session.md",
        tr("Markdown Files (*.md);;Text Files (*.txt);;All Files (*)"));
    if (fileName.isEmpty()) return;

    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, tr("Export Failed"), tr("Unable to write file: %1").arg(file.errorString()));
        return;
    }
    QTextStream out(&file);
    out << "# Proxmark3GUI Gemini Agent Session\n\n";
    out << m_plainTranscript;
    file.close();
}

void AgentTab::onUserPromptSubmitted(const QString &query)
{
    m_plainTranscript += QString("\n## User\n%1\n").arg(query);
    appendChatCard(tr("👤 You"), "#00e5ff", "#14202b", query.toHtmlEscaped().replace("\n", "<br>"));
}

void AgentTab::onAgentLog(const QString &message)
{
    m_plainTranscript += QString("\n> %1\n").arg(message);
    QString accent = message.contains("⚠️") ? "#ffab40" : "#ffd740";
    appendChatCard(tr("⚙️ Agent Activity"), accent, "#1d1c16", message.toHtmlEscaped().replace("\n", "<br>"));
}

void AgentTab::onAgentStateChanged(bool running)
{
    m_btnStop->setEnabled(running);
    if (running) {
        if (!hasPendingApproval()) {
            updateStatusPill(tr("● Running"), "#e040fb");
        }
    } else {
        clearPendingApproval();
        updateStatusPill(tr("● Idle"), "#00e676");
    }
}

void AgentTab::onThinking(const QString &statusMsg)
{
    if (!hasPendingApproval() && m_copilot && m_copilot->isAgentRunning()) {
        QString shortMsg = statusMsg.length() > 36 ? statusMsg.left(33) + "..." : statusMsg;
        updateStatusPill(QString("● %1").arg(shortMsg), "#ffd740");
    }
}

void AgentTab::onErrorOccurred(const QString &error)
{
    m_plainTranscript += QString("\n**Error:** %1\n").arg(error);
    appendChatCard(tr("⚠️ Error"), "#ff5252", "#281518", error.toHtmlEscaped());
}

void AgentTab::onResponseReady(const QString &response, const QStringList &suggestedCommands)
{
    m_plainTranscript += QString("\n## Gemini Agent\n%1\n").arg(response);
    appendChatCard(tr("🤖 Gemini Agent"), "#e040fb", "#1b1729", renderMarkdownToHtml(response));

    if (!suggestedCommands.isEmpty()) {
        for (const QString &cmd : suggestedCommands) {
            bool exists = false;
            for (int i = 0; i < m_cmdList->count(); ++i) {
                if (m_cmdList->item(i)->text() == cmd) {
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                m_cmdList->addItem(cmd);
            }
        }
        if (m_cmdList->count() > 0) {
            m_cmdList->setCurrentRow(m_cmdList->count() - 1);
        }
    }
}

void AgentTab::onToolCallRequested(const QString &callId, const QString &toolName, const QJsonObject &arguments, bool requiresApproval)
{
    m_traceCounter++;

    QString targetSummary;
    if (toolName == "run_pm3_command") {
        targetSummary = arguments["command"].toString();
    } else if (toolName == "switch_gui_tab") {
        targetSummary = arguments["tab_name"].toString();
    } else if (toolName == "read_dump_file_info") {
        targetSummary = arguments["filename"].toString();
    } else if (toolName == "list_workspace_files") {
        targetSummary = arguments["pattern"].toString("*");
    } else if (toolName == "emv_action") {
        QString act = arguments["action"].toString();
        QString fn = arguments["filename"].toString();
        targetSummary = fn.isEmpty() ? act : QString("%1 (%2)").arg(act, fn);
    } else if (toolName == "set_mifare_key") {
        QStringList parts;
        if (arguments.contains("card_type")) parts << arguments["card_type"].toString();
        if (arguments.contains("key")) {
            int sec = arguments.contains("sector") ? arguments["sector"].toInt(-1) : -1;
            parts << QString("%1 %2=%3")
                .arg(sec < 0 ? "all" : QString("s%1").arg(sec))
                .arg(arguments.contains("key_type") ? arguments["key_type"].toString() : "AB")
                .arg(arguments["key"].toString());
        }
        if (arguments.contains("load_file")) parts << arguments["load_file"].toString();
        targetSummary = parts.isEmpty() ? "—" : parts.join(", ");
    } else if (toolName == "set_lf_t55xx_ui") {
        QStringList parts;
        if (arguments.contains("lf_freq_khz")) parts << QString("%1 kHz").arg(arguments["lf_freq_khz"].toDouble(), 0, 'f', 1);
        if (arguments.contains("em410x_id")) parts << "EM410x:" + arguments["em410x_id"].toString();
        if (arguments.contains("t55xx_chip")) parts << arguments["t55xx_chip"].toString();
        targetSummary = parts.isEmpty() ? "—" : parts.join(", ");
    } else if (toolName == "get_mifare_state" || toolName == "get_emv_card_state" || toolName == "get_lf_config_state") {
        targetSummary = arguments.isEmpty() ? "inspect" : QString::fromUtf8(QJsonDocument(arguments).toJson(QJsonDocument::Compact));
    } else {
        targetSummary = QString::fromUtf8(QJsonDocument(arguments).toJson(QJsonDocument::Compact));
        if (targetSummary == "{}") targetSummary = "—";
    }

    QString statusStr = requiresApproval ? tr("Approval") : tr("Running");

    QTreeWidgetItem *item = new QTreeWidgetItem(m_traceTree);
    item->setText(0, QString::number(m_traceCounter));
    item->setText(1, toolName);
    item->setText(2, targetSummary);
    item->setText(3, statusStr);
    item->setData(0, Qt::UserRole, callId);
    item->setForeground(3, QBrush(requiresApproval ? QColor("#ff9100") : QColor("#ffd740")));
    m_traceTree->addTopLevelItem(item);
    m_traceTree->scrollToItem(item);

    TraceEntry entry;
    entry.callId = callId;
    entry.toolName = toolName;
    entry.arguments = arguments;
    entry.hasResult = false;
    entry.status = statusStr;

    m_traceItems.insert(callId, item);
    m_traceData.insert(callId, entry);
    m_traceTree->setCurrentItem(item);
}

void AgentTab::onToolResultSubmitted(const QString &callId, const QString &toolName, const QJsonObject &result)
{
    Q_UNUSED(toolName);
    if (!m_traceData.contains(callId)) return;

    TraceEntry &entry = m_traceData[callId];
    entry.result = result;
    entry.hasResult = true;

    bool ok = result["ok"].toBool(false);
    bool denied = result.contains("approved") && !result["approved"].toBool(true);
    if (denied) {
        entry.status = tr("Denied");
    } else if (ok) {
        entry.status = tr("OK");
    } else {
        entry.status = tr("Error");
    }

    if (m_traceItems.contains(callId)) {
        QTreeWidgetItem *item = m_traceItems[callId];
        item->setText(3, entry.status);
        QColor color = denied ? QColor("#ff9100") : (ok ? QColor("#00e676") : QColor("#ff5252"));
        item->setForeground(3, QBrush(color));
        if (m_traceTree->currentItem() == item) {
            onTraceSelectionChanged();
        }
    }
}

void AgentTab::requestToolApproval(const QString &callId, const QString &toolName, const QJsonObject &arguments)
{
    m_pendingApprovalCallId = callId;
    QString cmd = arguments["command"].toString();
    QString reason = arguments["reason"].toString();

    m_lblApprovalTitle->setText(tr("⚠️ Approval Required — %1").arg(toolName));
    m_lblApprovalCmd->setText(cmd.isEmpty()
        ? QString::fromUtf8(QJsonDocument(arguments).toJson(QJsonDocument::Compact))
        : cmd);
    m_lblApprovalReason->setText(reason.isEmpty()
        ? tr("This command may write, clone, modify, or run an attack against a card or device.")
        : tr("Reason: %1").arg(reason));
    m_approvalBanner->setVisible(true);
    updateStatusPill(tr("● Awaiting Approval"), "#ff9100");
}

void AgentTab::clearPendingApproval()
{
    m_pendingApprovalCallId.clear();
    m_approvalBanner->setVisible(false);
}

void AgentTab::onApproveClicked()
{
    if (m_pendingApprovalCallId.isEmpty()) return;
    QString callId = m_pendingApprovalCallId;
    clearPendingApproval();
    if (m_traceItems.contains(callId)) {
        m_traceItems[callId]->setText(3, tr("Running"));
        m_traceItems[callId]->setForeground(3, QBrush(QColor("#ffd740")));
    }
    updateStatusPill(tr("● Running"), "#e040fb");
    emit toolApprovalDecided(callId, true);
}

void AgentTab::onDenyClicked()
{
    if (m_pendingApprovalCallId.isEmpty()) return;
    QString callId = m_pendingApprovalCallId;
    clearPendingApproval();
    updateStatusPill(tr("● Running"), "#e040fb");
    emit toolApprovalDecided(callId, false);
}

void AgentTab::onTraceSelectionChanged()
{
    QTreeWidgetItem *item = m_traceTree->currentItem();
    if (!item) {
        m_traceDetail->clear();
        return;
    }

    QString callId = item->data(0, Qt::UserRole).toString();
    if (!m_traceData.contains(callId)) return;

    const TraceEntry &entry = m_traceData[callId];
    QString text;
    text += QString("=== %1 (%2) ===\n").arg(entry.toolName, entry.status);
    text += "Arguments:\n";
    text += QString::fromUtf8(QJsonDocument(entry.arguments).toJson(QJsonDocument::Indented));
    if (entry.hasResult) {
        text += "\nResult:\n";
        if (entry.result.contains("output") && entry.result["output"].isString()) {
            text += entry.result["output"].toString() + "\n";
            if (entry.result.contains("error")) {
                text += "\nError: " + entry.result["error"].toString() + "\n";
            }
        } else {
            text += QString::fromUtf8(QJsonDocument(entry.result).toJson(QJsonDocument::Indented));
        }
    } else {
        text += "\n(waiting for tool completion...)";
    }
    m_traceDetail->setPlainText(text);
}

void AgentTab::onRunSuggestedClicked()
{
    QListWidgetItem *item = m_cmdList->currentItem();
    if (!item) return;
    emit runPm3CommandRequested(item->text());
}

void AgentTab::onCopySuggestedClicked()
{
    QListWidgetItem *item = m_cmdList->currentItem();
    if (!item) return;
    QClipboard *cb = QApplication::clipboard();
    if (cb) {
        cb->setText(item->text());
    }
}
