#include "genai.h"
#include <QRegularExpression>
#include <QDebug>
#include <QUrl>

namespace {
const int kDefaultRequestTimeoutMs = 60000;
const int kMaxHistoryEntries = 24;
}

GenAICopilot::GenAICopilot(QObject *parent)
    : QObject(parent),
      m_backend(BACKEND_GEMINI),
      m_endpoint(defaultEndpointFor(BACKEND_GEMINI)),
      m_model(defaultModelFor(BACKEND_GEMINI)),
      m_apiKey(""),
      m_agentMode(true),
      m_approvalPolicy(APPROVAL_CONFIRM_WRITE),
      m_maxAgentSteps(8),
      m_activeReply(nullptr),
      m_isTestingConnection(false),
      m_agentRunning(false),
      m_aborted(false),
      m_currentStep(0),
      m_callCounter(0)
{
    m_netManager = new QNetworkAccessManager(this);
    connect(m_netManager, &QNetworkAccessManager::finished, this, &GenAICopilot::onNetworkReply);

    m_requestTimer = new QTimer(this);
    m_requestTimer->setSingleShot(true);
    connect(m_requestTimer, &QTimer::timeout, this, &GenAICopilot::onRequestTimeout);
}

GenAICopilot::~GenAICopilot()
{
    stopAgent();
}

QString GenAICopilot::defaultEndpointFor(BackendType backend)
{
    switch (backend) {
    case BACKEND_OLLAMA:
        return "http://localhost:11434/api/generate";
    case BACKEND_OPENAI:
        return "https://api.openai.com/v1/chat/completions";
    case BACKEND_GEMINI:
        return "https://generativelanguage.googleapis.com/v1beta";
    case BACKEND_BUILTIN:
    default:
        return "";
    }
}

QString GenAICopilot::defaultModelFor(BackendType backend)
{
    switch (backend) {
    case BACKEND_OLLAMA:
        return "llama3.2";
    case BACKEND_OPENAI:
        return "gpt-4o-mini";
    case BACKEND_GEMINI:
        return "gemini-2.5-flash";
    case BACKEND_BUILTIN:
    default:
        return "builtin-rfid-expert";
    }
}

QString GenAICopilot::resolvedApiKey() const
{
    QString key = m_apiKey.trimmed();
    if (!key.isEmpty()) {
        return key;
    }
    if (m_backend == BACKEND_GEMINI) {
        return QString::fromUtf8(qgetenv("GEMINI_API_KEY")).trimmed();
    }
    return QString();
}

void GenAICopilot::setMaxAgentSteps(int steps)
{
    if (steps < 1) steps = 1;
    if (steps > 25) steps = 25;
    m_maxAgentSteps = steps;
}

void GenAICopilot::loadSettings(QSettings *settings)
{
    if (!settings) return;
    settings->beginGroup("GenAI");
    m_backend = static_cast<BackendType>(settings->value("backend", static_cast<int>(BACKEND_GEMINI)).toInt());
    m_endpoint = settings->value("endpoint", defaultEndpointFor(m_backend)).toString();
    if (m_endpoint.trimmed().isEmpty()) {
        m_endpoint = defaultEndpointFor(m_backend);
    }
    m_model = settings->value("model", defaultModelFor(m_backend)).toString();
    if (m_model.trimmed().isEmpty()) {
        m_model = defaultModelFor(m_backend);
    }
    m_apiKey = settings->value("apiKey", "").toString();
    m_agentMode = settings->value("agentMode", true).toBool();
    m_approvalPolicy = static_cast<ApprovalPolicy>(settings->value("approvalPolicy", static_cast<int>(APPROVAL_CONFIRM_WRITE)).toInt());
    setMaxAgentSteps(settings->value("maxAgentSteps", 8).toInt());
    settings->endGroup();
}

void GenAICopilot::saveSettings(QSettings *settings)
{
    if (!settings) return;
    settings->beginGroup("GenAI");
    settings->setValue("backend", static_cast<int>(m_backend));
    settings->setValue("endpoint", m_endpoint);
    settings->setValue("model", m_model);
    settings->setValue("apiKey", m_apiKey);
    settings->setValue("agentMode", m_agentMode);
    settings->setValue("approvalPolicy", static_cast<int>(m_approvalPolicy));
    settings->setValue("maxAgentSteps", m_maxAgentSteps);
    settings->endGroup();
}

bool GenAICopilot::isWriteOrRiskyCommand(const QString &command)
{
    QString cmd = command.trimmed().toLower();
    if (cmd.isEmpty()) return true;

    // Reject shell chaining / redirection or script execution from auto-run
    if (cmd.contains(';') || cmd.contains("&&") || cmd.contains("||") ||
        cmd.contains('|') || cmd.contains('`') || cmd.contains("$(")) {
        return true;
    }

    // Help commands are always safe read-only
    if (cmd == "help" || cmd.endsWith(" -h") || cmd.endsWith(" --help") || cmd.endsWith(" help")) {
        return false;
    }

    // Explicit risky / write / attack / state-changing keywords
    static const QStringList riskyKeywords = {
        "write", "wrbl", "clone", "wipe", "cwipe", "csetuid", "csetblk", "cload",
        "restore", "lock", "sim", "autopwn", "chk", "fchk", "nested", "hardnested",
        "darkside", "brute", "flash", "reset", "tearoff", "elock", "eclr", "eload",
        "ewrite", "script", "system", "exec", "shell", "remove", "rm ", "del ",
        "set", "config", "modify", "format", "init", "auth", "decrypt", "crack",
        "attack", "emul", "spoof", "fuzz", "tx", "raw -", "apdu"
    };
    for (const QString &kw : riskyKeywords) {
        if (cmd.contains(kw)) {
            return true;
        }
    }

    // Safe read-only diagnostic command allowlist
    static const QStringList safeExactOrPrefixes = {
        "hw status", "hw version", "hw tune", "hw ping", "hw dbg", "hw readmem",
        "hf search", "lf search", "auto",
        "hf 14a info", "hf 14a reader", "hf 14a list",
        "hf 14b info", "hf 14b reader", "hf 14b list",
        "hf 15 info", "hf 15 reader", "hf 15 list",
        "hf iclass info", "hf iclass reader", "hf iclass list",
        "hf felica info", "hf felica reader", "hf felica list",
        "hf legic info",
        "hf mf info", "hf mf mad", "hf mf ndefread", "hf mf view", "hf mf list",
        "hf mfu info", "hf mfu ndefread", "hf mfu list",
        "hf emv scan", "hf emv search", "hf emv reader", "hf emv pse",
        "lf em 410x reader", "lf em 410x info",
        "lf hid reader", "lf indala reader", "lf awid reader", "lf io reader",
        "lf t55xx detect", "lf t55xx info",
        "lf read",
        "data plot", "data samples", "data info", "data print", "data hex2bin",
        "prefs show", "mem info", "rem "
    };

    for (const QString &safe : safeExactOrPrefixes) {
        if (cmd == safe || cmd.startsWith(safe + " ")) {
            return false;
        }
    }

    // Unknown commands default to requiring confirmation
    return true;
}

bool GenAICopilot::shouldRequireApproval(const QString &toolName, const QJsonObject &args) const
{
    if (toolName == "set_lf_t55xx_ui") {
        if (!args["apply_to_hardware"].toBool(false)) {
            return false;
        }
        return m_approvalPolicy != APPROVAL_AUTO_ALL;
    }

    if (toolName != "run_pm3_command") {
        // Inspection / navigation / GUI-table helper tools are non-destructive
        return false;
    }

    if (m_approvalPolicy == APPROVAL_AUTO_ALL) {
        return false;
    }
    if (m_approvalPolicy == APPROVAL_CONFIRM_ALL) {
        return true;
    }

    // APPROVAL_CONFIRM_WRITE
    QString cmd = args["command"].toString();
    return isWriteOrRiskyCommand(cmd);
}

void GenAICopilot::setAgentRunning(bool running)
{
    if (m_agentRunning != running) {
        m_agentRunning = running;
        emit agentStateChanged(running);
    }
}

void GenAICopilot::clearHistory()
{
    m_geminiHistory = QJsonArray();
    m_openaiHistory = QJsonArray();
    emit agentLog(tr("[🤖 Gemini Agent] Conversation history cleared."));
}

void GenAICopilot::stopAgent()
{
    bool wasRunning = m_agentRunning || (m_activeReply != nullptr) || !m_pendingToolCalls.isEmpty();
    m_aborted = true;
    m_requestTimer->stop();
    m_pendingToolCalls.clear();
    m_collectedToolResults.clear();

    if (m_activeReply) {
        QNetworkReply *reply = m_activeReply;
        m_activeReply = nullptr;
        reply->abort();
    }

    // Clean up any dangling model functionCall turn in Gemini history so future turns remain valid
    while (!m_geminiHistory.isEmpty()) {
        QJsonObject last = m_geminiHistory.last().toObject();
        bool hasFunctionCall = false;
        if (last["role"].toString() == "model") {
            QJsonArray parts = last["parts"].toArray();
            for (const QJsonValue &pv : parts) {
                if (pv.toObject().contains("functionCall")) {
                    hasFunctionCall = true;
                    break;
                }
            }
        }
        if (hasFunctionCall) {
            m_geminiHistory.removeLast();
        } else {
            break;
        }
    }

    // Clean up any dangling OpenAI assistant tool_calls turn
    while (!m_openaiHistory.isEmpty()) {
        QJsonObject last = m_openaiHistory.last().toObject();
        if (last["role"].toString() == "assistant" && last.contains("tool_calls")) {
            m_openaiHistory.removeLast();
        } else {
            break;
        }
    }

    setAgentRunning(false);
    if (wasRunning) {
        emit agentLog(tr("[🤖 Gemini Agent] Stopped by user."));
        emit thinking(tr("Agent stopped"));
    }
}

void GenAICopilot::ask(const QString &userQuery, const QString &terminalContext)
{
    if (m_agentRunning) {
        stopAgent();
    }

    m_isTestingConnection = false;
    m_aborted = false;
    m_currentStep = 0;
    m_pendingToolCalls.clear();
    m_collectedToolResults.clear();
    m_pendingQuery = userQuery;
    m_pendingContext = terminalContext;
    emit userPromptSubmitted(userQuery);

    if (m_backend == BACKEND_BUILTIN) {
        emit thinking(tr("Built-in RFID Expert analyzing query..."));
        QStringList cmds;
        QString answer = solveWithBuiltinEngine(userQuery, terminalContext, cmds);
        emit responseReady(answer, cmds);
        return;
    }

    if (m_backend == BACKEND_OLLAMA) {
        setAgentRunning(true);
        emit thinking(tr("Ollama is analyzing query..."));
        sendOllamaRequest(userQuery, terminalContext);
        return;
    }

    if (m_backend == BACKEND_GEMINI) {
        if (resolvedApiKey().isEmpty()) {
            QStringList cmds;
            QString fallbackAnswer = solveWithBuiltinEngine(userQuery, terminalContext, cmds);
            QString msg = tr("[⚠️ Gemini API key not configured. Set it in Settings → GenAI Copilot Configuration or export GEMINI_API_KEY. Falling back to Built-in RFID Expert.]\n\n%1")
                .arg(fallbackAnswer);
            emit responseReady(msg, cmds);
            return;
        }

        setAgentRunning(true);
        QString userText = userQuery;
        if (!terminalContext.trimmed().isEmpty()) {
            userText = QString("Recent Proxmark3 Console Output (tail):\n```\n%1\n```\n\nUser Request:\n%2")
                .arg(terminalContext.right(2000), userQuery);
        }

        QJsonObject userTurn;
        userTurn["role"] = "user";
        QJsonArray parts;
        QJsonObject textPart;
        textPart["text"] = userText;
        parts.append(textPart);
        userTurn["parts"] = parts;
        m_geminiHistory.append(userTurn);
        trimHistories();

        emit thinking(m_agentMode
            ? tr("Gemini Agent thinking (step 1/%1)...").arg(m_maxAgentSteps)
            : tr("Gemini is analyzing query..."));
        sendGeminiRequest(m_agentMode);
        return;
    }

    if (m_backend == BACKEND_OPENAI) {
        setAgentRunning(true);
        QString userText = userQuery;
        if (!terminalContext.trimmed().isEmpty()) {
            userText = QString("Recent Terminal Context:\n%1\n\nUser Question:\n%2")
                .arg(terminalContext.right(1500), userQuery);
        }
        QJsonObject userMsg;
        userMsg["role"] = "user";
        userMsg["content"] = userText;
        m_openaiHistory.append(userMsg);
        trimHistories();

        emit thinking(m_agentMode
            ? tr("Agent thinking (step 1/%1)...").arg(m_maxAgentSteps)
            : tr("GenAI Copilot is analyzing query..."));
        sendOpenAIRequest(m_agentMode);
        return;
    }
}

void GenAICopilot::explainOutput(const QString &terminalContext)
{
    QString query = m_agentMode && (m_backend == BACKEND_GEMINI || m_backend == BACKEND_OPENAI)
        ? tr("Analyze the latest Proxmark3 terminal output, identify the tag/card type and any vulnerabilities, run safe read-only diagnostic commands if additional info is needed, and recommend the best next steps.")
        : tr("Explain the latest Proxmark3 terminal output, detect card vulnerabilities, and recommend the best next commands.");
    ask(query, terminalContext);
}

QUrl GenAICopilot::buildGeminiUrl() const
{
    QString model = m_model.trimmed().isEmpty() ? defaultModelFor(BACKEND_GEMINI) : m_model.trimmed();
    QString base = m_endpoint.trimmed().isEmpty() ? defaultEndpointFor(BACKEND_GEMINI) : m_endpoint.trimmed();

    if (base.contains(":generateContent")) {
        base.replace("{model}", model);
        return QUrl(base);
    }

    while (base.endsWith('/')) {
        base.chop(1);
    }

    if (base.endsWith("/models")) {
        return QUrl(QString("%1/%2:generateContent").arg(base, model));
    }
    return QUrl(QString("%1/models/%2:generateContent").arg(base, model));
}

QUrl GenAICopilot::buildGeminiModelsUrl() const
{
    QString base = m_endpoint.trimmed().isEmpty() ? defaultEndpointFor(BACKEND_GEMINI) : m_endpoint.trimmed();
    int modelsPos = base.indexOf("/models");
    if (modelsPos != -1) {
        base = base.left(modelsPos);
    }
    while (base.endsWith('/')) {
        base.chop(1);
    }
    return QUrl(QString("%1/models").arg(base));
}

QString GenAICopilot::buildAgentSystemPrompt() const
{
    if (!m_agentMode) {
        return "You are an elite Proxmark3 and RFID/NFC/EMV security copilot inside Proxmark3GUI. "
               "Answer concisely and accurately. Format actionable Proxmark3 commands on lines starting with 'pm3> <command>'.";
    }

    return "You are an autonomous agentic Proxmark3 & RFID/NFC/EMV security researcher embedded inside Proxmark3GUI.\n"
           "You have direct tool access to the Proxmark3 hardware client and every GUI module:\n"
           "- `get_pm3_status`: Check whether Proxmark3 is connected, active client firmware (Official vs Iceman/RRG), working directory, active tab, and serial ports.\n"
           "- `run_pm3_command`: Execute a Proxmark3 CLI command and observe its real terminal output.\n"
           "- `get_console_output`: Read recent console logs if you need more context.\n"
           "- `switch_gui_tab`: Navigate the user to a relevant Proxmark3GUI tab (EMV Smartcard, AI Agent, Mifare, LF, T55xx, Hardware, Settings).\n"
           "- `list_workspace_files` / `read_dump_file_info`: List and inspect dump/key/trace files in the PM3 working directory.\n"
           "- `get_mifare_state`: Inspect the Mifare tab's card type, UID, loaded sector keys (Key A/B), and populated data blocks.\n"
           "- `set_mifare_key`: Populate verified 12-hex Mifare keys, change Mifare card type, or load a dump/key file into the Mifare tab.\n"
           "- `get_emv_card_state`: Inspect the EMV Smartcard tab's parsed card metadata (brand, masked PAN, expiry, UID, AID, ARQC/ATC/CID) and TLV tree.\n"
           "- `emv_action`: Trigger EMV tab actions (`scan_live`, `search_applets`, `card_info`, `load_dump`) to refresh the EMV visual card & TLV parser.\n"
           "- `get_lf_config_state`: Read LF tab frequency/divisor/sampling configuration and T55xx tab EM410x ID/chip selection.\n"
           "- `set_lf_t55xx_ui`: Configure LF target frequency (kHz) or pre-fill an EM410x ID & target chip (T55x7/T5555) in the T55xx tab.\n\n"
           "Agentic Operating Rules:\n"
           "1. Plan and act iteratively: proactively call discovery & module inspection tools before proposing or running follow-up actions.\n"
           "2. Never fabricate or hallucinate Proxmark3 output or card data. Report only values observed from tool results or console context.\n"
           "3. Prefer safe read-only discovery commands first. Write/clone/wipe/attack commands prompt the user inline for approval; always provide a clear `reason`.\n"
           "4. If Proxmark3 is disconnected or the user declines a command, gracefully adapt and provide exact `pm3> <command>` lines.\n"
           "5. Keep your final response concise, structured, and actionable. Format any follow-up manual commands on lines starting with `pm3> <command>`.";
}

QJsonArray GenAICopilot::buildGeminiToolDeclarations() const
{
    QJsonArray decls;

    // 1. run_pm3_command
    {
        QJsonObject fn;
        fn["name"] = "run_pm3_command";
        fn["description"] = "Execute a Proxmark3 client command (such as 'hf search', 'lf search', 'hw tune', 'hw status', 'hf 14a info', 'hf mf info', 'hf emv scan', 'lf t55xx detect', etc.) and capture its console output.";

        QJsonObject params;
        params["type"] = "OBJECT";
        QJsonObject props;

        QJsonObject pCmd;
        pCmd["type"] = "STRING";
        pCmd["description"] = "Exact Proxmark3 CLI command to run (without 'pm3>' prefix).";
        props["command"] = pCmd;

        QJsonObject pTimeout;
        pTimeout["type"] = "INTEGER";
        pTimeout["description"] = "Optional output quiet-period timeout in milliseconds (default 4000, max 30000).";
        props["timeout_ms"] = pTimeout;

        QJsonObject pReason;
        pReason["type"] = "STRING";
        pReason["description"] = "Short human-readable explanation of why this command is being run.";
        props["reason"] = pReason;

        params["properties"] = props;
        QJsonArray req;
        req.append("command");
        params["required"] = req;

        fn["parameters"] = params;
        decls.append(fn);
    }

    // 2. get_pm3_status
    {
        QJsonObject fn;
        fn["name"] = "get_pm3_status";
        fn["description"] = "Check Proxmark3 connection state, client flavor (Iceman/RRG vs Official), working directory, active GUI tab, and available serial ports.";

        QJsonObject params;
        params["type"] = "OBJECT";
        params["properties"] = QJsonObject();
        fn["parameters"] = params;
        decls.append(fn);
    }

    // 3. get_console_output
    {
        QJsonObject fn;
        fn["name"] = "get_console_output";
        fn["description"] = "Read the latest Proxmark3 console log output.";

        QJsonObject params;
        params["type"] = "OBJECT";
        QJsonObject props;
        QJsonObject pMax;
        pMax["type"] = "INTEGER";
        pMax["description"] = "Maximum trailing characters to read (default 3000, max 12000).";
        props["max_chars"] = pMax;
        params["properties"] = props;
        fn["parameters"] = params;
        decls.append(fn);
    }

    // 4. switch_gui_tab
    {
        QJsonObject fn;
        fn["name"] = "switch_gui_tab";
        fn["description"] = "Switch the active tab in Proxmark3GUI (e.g. 'EMV Smartcard', 'Mifare', 'LF', 'T55xx', 'Hardware', 'Settings').";

        QJsonObject params;
        params["type"] = "OBJECT";
        QJsonObject props;
        QJsonObject pTab;
        pTab["type"] = "STRING";
        pTab["description"] = "Name or partial name of the tab to activate.";
        props["tab_name"] = pTab;
        params["properties"] = props;
        QJsonArray req;
        req.append("tab_name");
        params["required"] = req;
        fn["parameters"] = params;
        decls.append(fn);
    }

    // 5. list_workspace_files
    {
        QJsonObject fn;
        fn["name"] = "list_workspace_files";
        fn["description"] = "List files (dumps, keys, traces, json, bin, eml) in the Proxmark3 client working directory.";

        QJsonObject params;
        params["type"] = "OBJECT";
        QJsonObject props;
        QJsonObject pPat;
        pPat["type"] = "STRING";
        pPat["description"] = "Optional wildcard filter like '*.bin', '*.json', '*.dic', or '*'.";
        props["pattern"] = pPat;
        params["properties"] = props;
        fn["parameters"] = params;
        decls.append(fn);
    }

    // 6. read_dump_file_info
    {
        QJsonObject fn;
        fn["name"] = "read_dump_file_info";
        fn["description"] = "Inspect a dump, key, or trace file in the Proxmark3 working directory (size, format, and safe text or hex preview up to 4KB).";

        QJsonObject params;
        params["type"] = "OBJECT";
        QJsonObject props;
        QJsonObject pFile;
        pFile["type"] = "STRING";
        pFile["description"] = "Relative filename inside the Proxmark3 working directory.";
        props["filename"] = pFile;
        params["properties"] = props;
        QJsonArray req;
        req.append("filename");
        params["required"] = req;
        fn["parameters"] = params;
        decls.append(fn);
    }

    // 7. get_mifare_state
    {
        QJsonObject fn;
        fn["name"] = "get_mifare_state";
        fn["description"] = "Inspect the Mifare Classic tab's current card type (Mini/1K/2K/4K), UID from Block 0, populated sector keys (Key A/B), and populated data blocks.";

        QJsonObject params;
        params["type"] = "OBJECT";
        QJsonObject props;
        QJsonObject pIncludeBlocks;
        pIncludeBlocks["type"] = "BOOLEAN";
        pIncludeBlocks["description"] = "If true, include populated block hex values (default false to keep response compact).";
        props["include_blocks"] = pIncludeBlocks;
        QJsonObject pSector;
        pSector["type"] = "INTEGER";
        pSector["description"] = "Optional single sector index (0-39) to inspect in detail.";
        props["sector"] = pSector;
        params["properties"] = props;
        fn["parameters"] = params;
        decls.append(fn);
    }

    // 8. set_mifare_key
    {
        QJsonObject fn;
        fn["name"] = "set_mifare_key";
        fn["description"] = "Populate a Mifare Classic key (12 hex characters) into the Mifare tab's Key table, optionally switch Mifare card type, or load a dump/key file from the PM3 working directory.";

        QJsonObject params;
        params["type"] = "OBJECT";
        QJsonObject props;
        QJsonObject pSector;
        pSector["type"] = "INTEGER";
        pSector["description"] = "Sector number (0-39), or -1 to fill all sectors with the provided key.";
        props["sector"] = pSector;
        QJsonObject pKeyType;
        pKeyType["type"] = "STRING";
        pKeyType["description"] = "Key type: 'A', 'B', or 'AB' (both).";
        props["key_type"] = pKeyType;
        QJsonObject pKey;
        pKey["type"] = "STRING";
        pKey["description"] = "12-character hexadecimal Mifare key (e.g. 'FFFFFFFFFFFF').";
        props["key"] = pKey;
        QJsonObject pCardType;
        pCardType["type"] = "STRING";
        pCardType["description"] = "Optional card type to select: 'mini', '1k', '2k', or '4k'.";
        props["card_type"] = pCardType;
        QJsonObject pLoadFile;
        pLoadFile["type"] = "STRING";
        pLoadFile["description"] = "Optional relative dump or key filename in the working directory to load into the Mifare tab.";
        props["load_file"] = pLoadFile;
        params["properties"] = props;
        fn["parameters"] = params;
        decls.append(fn);
    }

    // 9. get_emv_card_state
    {
        QJsonObject fn;
        fn["name"] = "get_emv_card_state";
        fn["description"] = "Read the EMV Smartcard tab's currently loaded or scanned card metadata (brand, masked PAN, expiry, service code, UID, AID, mode, ARQC, ATC, CID, IAD) and parsed TLV entries.";

        QJsonObject params;
        params["type"] = "OBJECT";
        QJsonObject props;
        QJsonObject pTlv;
        pTlv["type"] = "BOOLEAN";
        pTlv["description"] = "If true, include parsed TLV tree rows (up to 80 tags, default true).";
        props["include_tlv"] = pTlv;
        params["properties"] = props;
        fn["parameters"] = params;
        decls.append(fn);
    }

    // 10. emv_action
    {
        QJsonObject fn;
        fn["name"] = "emv_action";
        fn["description"] = "Trigger a safe EMV Smartcard tab inspection action and switch to the EMV tab.";

        QJsonObject params;
        params["type"] = "OBJECT";
        QJsonObject props;
        QJsonObject pAct;
        pAct["type"] = "STRING";
        pAct["description"] = "Action to run: 'scan_live', 'search_applets', 'card_info', or 'load_dump'.";
        props["action"] = pAct;
        QJsonObject pFile;
        pFile["type"] = "STRING";
        pFile["description"] = "Relative JSON/dump filename in working directory when action is 'load_dump'.";
        props["filename"] = pFile;
        params["properties"] = props;
        QJsonArray req;
        req.append("action");
        params["required"] = req;
        fn["parameters"] = params;
        decls.append(fn);
    }

    // 11. get_lf_config_state
    {
        QJsonObject fn;
        fn["name"] = "get_lf_config_state";
        fn["description"] = "Read the LF tab's current sampling/frequency configuration (divisor, frequency kHz, bits per sample, decimation, averaging, threshold, skip) and T55xx tab's EM410x ID & chip target.";

        QJsonObject params;
        params["type"] = "OBJECT";
        params["properties"] = QJsonObject();
        fn["parameters"] = params;
        decls.append(fn);
    }

    // 12. set_lf_t55xx_ui
    {
        QJsonObject fn;
        fn["name"] = "set_lf_t55xx_ui";
        fn["description"] = "Update LF frequency in the LF tab or pre-fill an EM410x ID and target chip (T55x7/T5555) in the T55xx tab. Optionally apply LF config to hardware (prompts for approval).";

        QJsonObject params;
        params["type"] = "OBJECT";
        QJsonObject props;
        QJsonObject pFreq;
        pFreq["type"] = "NUMBER";
        pFreq["description"] = "Optional LF frequency in kHz (e.g. 125 or 134.2) to configure in the LF tab.";
        props["lf_freq_khz"] = pFreq;
        QJsonObject pApplyHw;
        pApplyHw["type"] = "BOOLEAN";
        pApplyHw["description"] = "If true and lf_freq_khz is set, also push LF config to Proxmark3 hardware (requires approval). Default false.";
        props["apply_to_hardware"] = pApplyHw;
        QJsonObject pEmId;
        pEmId["type"] = "STRING";
        pEmId["description"] = "Optional 10-hex-character EM410x ID to populate in the T55xx tab clone field.";
        props["em410x_id"] = pEmId;
        QJsonObject pChip;
        pChip["type"] = "STRING";
        pChip["description"] = "Optional T55xx target chip radio button: 't55x7' or 't5555'.";
        props["t55xx_chip"] = pChip;
        QJsonObject pReason;
        pReason["type"] = "STRING";
        pReason["description"] = "Optional explanation shown if hardware apply approval is requested.";
        props["reason"] = pReason;
        params["properties"] = props;
        fn["parameters"] = params;
        decls.append(fn);
    }

    QJsonObject toolWrapper;
    toolWrapper["functionDeclarations"] = decls;
    QJsonArray tools;
    tools.append(toolWrapper);
    return tools;
}

QJsonArray GenAICopilot::buildOpenAIToolDeclarations() const
{
    QJsonArray geminiTools = buildGeminiToolDeclarations();
    QJsonArray decls = geminiTools[0].toObject()["functionDeclarations"].toArray();
    QJsonArray openaiTools;

    for (const QJsonValue &val : decls) {
        QJsonObject decl = val.toObject();
        QJsonObject params = decl["parameters"].toObject();
        params["type"] = "object";
        QJsonObject props = params["properties"].toObject();
        for (const QString &k : props.keys()) {
            QJsonObject p = props[k].toObject();
            p["type"] = p["type"].toString().toLower();
            props[k] = p;
        }
        params["properties"] = props;

        QJsonObject fn;
        fn["name"] = decl["name"];
        fn["description"] = decl["description"];
        fn["parameters"] = params;

        QJsonObject tool;
        tool["type"] = "function";
        tool["function"] = fn;
        openaiTools.append(tool);
    }
    return openaiTools;
}

void GenAICopilot::testConnection()
{
    if (m_agentRunning) {
        stopAgent();
    }
    m_isTestingConnection = true;
    m_aborted = false;
    emit thinking(tr("Testing GenAI connection..."));

    if (m_backend == BACKEND_BUILTIN) {
        m_isTestingConnection = false;
        emit testConnectionResult(true, tr("Built-in Offline RFID Expert is ready and functional!"));
        return;
    }

    if (m_backend == BACKEND_OLLAMA) {
        QUrl url(m_endpoint.isEmpty() ? defaultEndpointFor(BACKEND_OLLAMA) : m_endpoint);
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

        QJsonObject json;
        json["model"] = m_model.isEmpty() ? defaultModelFor(BACKEND_OLLAMA) : m_model;
        json["prompt"] = "Respond with 'OK'";
        json["stream"] = false;

        m_activeReply = m_netManager->post(req, QJsonDocument(json).toJson());
        m_requestTimer->start(20000);
        return;
    }

    if (m_backend == BACKEND_GEMINI) {
        QString key = resolvedApiKey();
        if (key.isEmpty()) {
            m_isTestingConnection = false;
            emit testConnectionResult(false, tr("Missing Gemini API key. Enter an API key or set the GEMINI_API_KEY environment variable."));
            return;
        }

        QUrl url = buildGeminiUrl();
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        req.setRawHeader("x-goog-api-key", key.toUtf8());

        QJsonObject json;
        QJsonArray contents;
        QJsonObject userTurn;
        userTurn["role"] = "user";
        QJsonArray parts;
        QJsonObject part;
        part["text"] = "Reply with OK.";
        parts.append(part);
        userTurn["parts"] = parts;
        contents.append(userTurn);
        json["contents"] = contents;

        m_activeReply = m_netManager->post(req, QJsonDocument(json).toJson());
        m_requestTimer->start(20000);
        return;
    }

    if (m_backend == BACKEND_OPENAI) {
        QUrl url(m_endpoint.isEmpty() ? defaultEndpointFor(BACKEND_OPENAI) : m_endpoint);
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        if (!m_apiKey.isEmpty()) {
            req.setRawHeader("Authorization", QString("Bearer " + m_apiKey).toUtf8());
        }

        QJsonObject json;
        json["model"] = m_model.isEmpty() ? defaultModelFor(BACKEND_OPENAI) : m_model;
        QJsonArray messages;
        QJsonObject msg;
        msg["role"] = "user";
        msg["content"] = "Ping";
        messages.append(msg);
        json["messages"] = messages;

        m_activeReply = m_netManager->post(req, QJsonDocument(json).toJson());
        m_requestTimer->start(20000);
    }
}

void GenAICopilot::sendOllamaRequest(const QString &prompt, const QString &context)
{
    QUrl url(m_endpoint.isEmpty() ? defaultEndpointFor(BACKEND_OLLAMA) : m_endpoint);
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QString fullPrompt = QString(
        "You are an expert RFID/NFC security researcher and Proxmark3 assistant.\n"
        "Terminal Output Context:\n%1\n\n"
        "User Request:\n%2\n\n"
        "Provide a concise, helpful explanation and explicitly format any recommended Proxmark3 commands on lines starting with 'pm3> <command>'."
    ).arg(context.right(1500), prompt);

    QJsonObject json;
    json["model"] = m_model.isEmpty() ? defaultModelFor(BACKEND_OLLAMA) : m_model;
    json["prompt"] = fullPrompt;
    json["stream"] = false;

    m_activeReply = m_netManager->post(req, QJsonDocument(json).toJson());
    m_requestTimer->start(kDefaultRequestTimeoutMs);
}

void GenAICopilot::sendGeminiRequest(bool allowTools)
{
    if (m_aborted) return;

    QUrl url = buildGeminiUrl();
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QString key = resolvedApiKey();
    if (!key.isEmpty()) {
        req.setRawHeader("x-goog-api-key", key.toUtf8());
    }

    QJsonObject json;

    QJsonObject sysInst;
    QJsonArray sysParts;
    QJsonObject sysPart;
    sysPart["text"] = buildAgentSystemPrompt();
    sysParts.append(sysPart);
    sysInst["parts"] = sysParts;
    json["system_instruction"] = sysInst;

    json["contents"] = m_geminiHistory;

    if (allowTools) {
        json["tools"] = buildGeminiToolDeclarations();
    }

    QJsonObject genCfg;
    genCfg["temperature"] = 0.2;
    json["generationConfig"] = genCfg;

    m_activeReply = m_netManager->post(req, QJsonDocument(json).toJson(QJsonDocument::Compact));
    m_requestTimer->start(kDefaultRequestTimeoutMs);
}

void GenAICopilot::sendOpenAIRequest(bool allowTools)
{
    if (m_aborted) return;

    QUrl url(m_endpoint.isEmpty() ? defaultEndpointFor(BACKEND_OPENAI) : m_endpoint);
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (!m_apiKey.isEmpty()) {
        req.setRawHeader("Authorization", QString("Bearer " + m_apiKey).toUtf8());
    }

    QJsonObject json;
    json["model"] = m_model.isEmpty() ? defaultModelFor(BACKEND_OPENAI) : m_model;

    QJsonArray messages;
    QJsonObject sysMsg;
    sysMsg["role"] = "system";
    sysMsg["content"] = buildAgentSystemPrompt();
    messages.append(sysMsg);

    for (const QJsonValue &v : m_openaiHistory) {
        messages.append(v);
    }
    json["messages"] = messages;

    if (allowTools) {
        json["tools"] = buildOpenAIToolDeclarations();
        json["tool_choice"] = "auto";
    }

    m_activeReply = m_netManager->post(req, QJsonDocument(json).toJson(QJsonDocument::Compact));
    m_requestTimer->start(kDefaultRequestTimeoutMs);
}

void GenAICopilot::onRequestTimeout()
{
    if (m_activeReply) {
        emit agentLog(tr("[⚠️ GenAI Copilot] Request timed out after %1s.").arg(kDefaultRequestTimeoutMs / 1000));
        m_activeReply->abort();
    }
}

QString GenAICopilot::extractApiErrorMessage(const QByteArray &rawData, const QString &fallback) const
{
    QJsonDocument errDoc = QJsonDocument::fromJson(rawData);
    if (errDoc.isObject()) {
        QJsonObject root = errDoc.object();
        if (root.contains("error")) {
            QJsonValue errVal = root["error"];
            if (errVal.isObject()) {
                QString msg = errVal.toObject()["message"].toString();
                if (!msg.isEmpty()) return msg;
            } else if (errVal.isString() && !errVal.toString().isEmpty()) {
                return errVal.toString();
            }
        }
        if (root.contains("message") && root["message"].isString()) {
            return root["message"].toString();
        }
    }
    return fallback;
}

void GenAICopilot::fetchAvailableModels()
{
    if (m_backend == BACKEND_BUILTIN) {
        emit availableModelsReady(QStringList() << "builtin-rfid-expert", QString());
        return;
    }

    if (m_backend == BACKEND_GEMINI) {
        QString key = resolvedApiKey();
        if (key.isEmpty()) {
            emit availableModelsReady(QStringList(), tr("Set a Gemini API key or export GEMINI_API_KEY to fetch live Gemini models."));
            return;
        }
        QUrl url = buildGeminiModelsUrl();
        QNetworkRequest req(url);
        req.setRawHeader("x-goog-api-key", key.toUtf8());
        QNetworkReply *r = m_netManager->get(req);
        r->setProperty("genai_req_type", "models");
        r->setProperty("genai_backend", static_cast<int>(BACKEND_GEMINI));
        return;
    }

    if (m_backend == BACKEND_OLLAMA) {
        QUrl url(m_endpoint.isEmpty() ? defaultEndpointFor(BACKEND_OLLAMA) : m_endpoint);
        url.setPath("/api/tags");
        QNetworkRequest req(url);
        QNetworkReply *r = m_netManager->get(req);
        r->setProperty("genai_req_type", "models");
        r->setProperty("genai_backend", static_cast<int>(BACKEND_OLLAMA));
        return;
    }

    if (m_backend == BACKEND_OPENAI) {
        QUrl url(m_endpoint.isEmpty() ? defaultEndpointFor(BACKEND_OPENAI) : m_endpoint);
        QString path = url.path();
        int idx = path.indexOf("/chat/completions");
        if (idx != -1) {
            url.setPath(path.left(idx) + "/models");
        } else {
            url.setPath("/v1/models");
        }
        QNetworkRequest req(url);
        if (!m_apiKey.isEmpty()) {
            req.setRawHeader("Authorization", QString("Bearer " + m_apiKey).toUtf8());
        }
        QNetworkReply *r = m_netManager->get(req);
        r->setProperty("genai_req_type", "models");
        r->setProperty("genai_backend", static_cast<int>(BACKEND_OPENAI));
    }
}

void GenAICopilot::handleModelsReply(QNetworkReply *reply, const QByteArray &rawData)
{
    if (reply->error() != QNetworkReply::NoError) {
        QString detail = extractApiErrorMessage(rawData, reply->errorString());
        emit availableModelsReady(QStringList(), detail);
        return;
    }

    QJsonDocument doc = QJsonDocument::fromJson(rawData);
    if (!doc.isObject()) {
        emit availableModelsReady(QStringList(), tr("Invalid JSON returned by models endpoint."));
        return;
    }

    BackendType backend = static_cast<BackendType>(reply->property("genai_backend").toInt());
    QStringList preferred;
    QStringList others;

    if (backend == BACKEND_GEMINI) {
        QJsonArray arr = doc.object()["models"].toArray();
        for (const QJsonValue &v : arr) {
            QJsonObject obj = v.toObject();
            QJsonArray methods = obj["supportedGenerationMethods"].toArray();
            bool supportsGen = false;
            for (const QJsonValue &m : methods) {
                if (m.toString() == "generateContent") {
                    supportsGen = true;
                    break;
                }
            }
            if (!supportsGen) continue;

            QString name = obj["name"].toString();
            if (name.startsWith("models/")) {
                name = name.mid(7);
            }
            if (name.isEmpty()) continue;

            if (name.startsWith("gemini-2.5") || name.startsWith("gemini-2.0")) {
                if (!preferred.contains(name)) preferred.append(name);
            } else if (name.startsWith("gemini-")) {
                if (!others.contains(name)) others.append(name);
            }
        }
        preferred.sort();
        others.sort();
        emit availableModelsReady(preferred + others, QString());
        return;
    }

    if (backend == BACKEND_OLLAMA) {
        QJsonArray arr = doc.object()["models"].toArray();
        for (const QJsonValue &v : arr) {
            QString name = v.toObject()["name"].toString();
            if (!name.isEmpty() && !others.contains(name)) {
                others.append(name);
            }
        }
        others.sort();
        emit availableModelsReady(others, QString());
        return;
    }

    // BACKEND_OPENAI
    QJsonArray arr = doc.object()["data"].toArray();
    for (const QJsonValue &v : arr) {
        QString id = v.toObject()["id"].toString();
        if (!id.isEmpty() && !others.contains(id)) {
            others.append(id);
        }
    }
    others.sort();
    emit availableModelsReady(others, QString());
}

void GenAICopilot::onNetworkReply(QNetworkReply *reply)
{
    reply->deleteLater();
    QByteArray rawData = reply->readAll();

    if (reply->property("genai_req_type").toString() == "models") {
        handleModelsReply(reply, rawData);
        return;
    }

    if (reply == m_activeReply) {
        m_activeReply = nullptr;
    }
    m_requestTimer->stop();

    if (m_isTestingConnection) {
        m_isTestingConnection = false;
        if (reply->error() == QNetworkReply::NoError) {
            QString modeNote = (m_backend == BACKEND_GEMINI && m_agentMode)
                ? tr(" (Native Agentic Function Calling enabled)")
                : QString();
            emit testConnectionResult(true, tr("Successfully connected to %1%2!").arg(m_model, modeNote));
        } else {
            QString detail = extractApiErrorMessage(rawData, reply->errorString());
            emit testConnectionResult(false, tr("Connection error: %1").arg(detail));
        }
        return;
    }

    if (m_aborted || reply->error() == QNetworkReply::OperationCanceledError) {
        setAgentRunning(false);
        return;
    }

    if (reply->error() != QNetworkReply::NoError) {
        QString detail = extractApiErrorMessage(rawData, reply->errorString());
        emit errorOccurred(detail);

        // If we haven't executed any agentic steps yet, fall back gracefully to Built-in RFID Expert
        if (m_currentStep == 0) {
            if (m_backend == BACKEND_GEMINI && !m_geminiHistory.isEmpty()) {
                m_geminiHistory.removeLast();
            } else if (m_backend == BACKEND_OPENAI && !m_openaiHistory.isEmpty()) {
                m_openaiHistory.removeLast();
            }
            setAgentRunning(false);
            QStringList cmds;
            QString fallbackAnswer = solveWithBuiltinEngine(m_pendingQuery, m_pendingContext, cmds);
            QString errorNote = tr("[⚠️ Remote GenAI backend error: %1. Falling back to Built-in RFID Expert.]\n\n%2")
                .arg(detail, fallbackAnswer);
            emit responseReady(errorNote, cmds);
        } else {
            setAgentRunning(false);
            finishAgentTurn(tr("[⚠️ Agent interrupted by API error on step %1: %2]").arg(m_currentStep + 1).arg(detail));
        }
        return;
    }

    QJsonDocument doc = QJsonDocument::fromJson(rawData);
    if (!doc.isObject()) {
        setAgentRunning(false);
        emit errorOccurred(tr("Invalid JSON response from GenAI backend."));
        finishAgentTurn(tr("Received an unreadable response from the AI backend."));
        return;
    }

    if (m_backend == BACKEND_GEMINI) {
        handleGeminiReply(doc);
    } else if (m_backend == BACKEND_OPENAI) {
        handleOpenAIReply(doc);
    } else if (m_backend == BACKEND_OLLAMA) {
        QString rawAnswer = doc.object()["response"].toString();
        setAgentRunning(false);
        if (rawAnswer.trimmed().isEmpty()) {
            QStringList cmds;
            rawAnswer = solveWithBuiltinEngine(m_pendingQuery, m_pendingContext, cmds);
            emit responseReady(rawAnswer, cmds);
            return;
        }
        finishAgentTurn(rawAnswer);
    }
}

void GenAICopilot::handleGeminiReply(const QJsonDocument &doc)
{
    QJsonObject root = doc.object();
    QJsonArray candidates = root["candidates"].toArray();
    if (candidates.isEmpty()) {
        QString blockReason = root["promptFeedback"].toObject()["blockReason"].toString();
        QString msg = blockReason.isEmpty()
            ? tr("Gemini returned no candidates.")
            : tr("Gemini blocked the response (reason: %1).").arg(blockReason);
        setAgentRunning(false);
        finishAgentTurn(msg);
        return;
    }

    QJsonObject candidate = candidates[0].toObject();
    QJsonObject content = candidate["content"].toObject();
    QJsonArray parts = content["parts"].toArray();

    // Record exact model content (including thoughtSignature / functionCall) in history
    QJsonObject modelTurn;
    modelTurn["role"] = "model";
    modelTurn["parts"] = parts;
    m_geminiHistory.append(modelTurn);
    trimHistories();

    QStringList visibleTextParts;
    QList<PendingToolCall> toolCalls;

    for (const QJsonValue &pv : parts) {
        QJsonObject part = pv.toObject();
        if (part.contains("functionCall")) {
            QJsonObject fc = part["functionCall"].toObject();
            PendingToolCall tc;
            tc.name = fc["name"].toString();
            tc.args = fc["args"].toObject();
            tc.callId = fc.contains("id") && !fc["id"].toString().isEmpty()
                ? fc["id"].toString()
                : QString("gemini_call_%1").arg(++m_callCounter);
            if (!tc.name.isEmpty()) {
                toolCalls.append(tc);
            }
        } else if (part.contains("text")) {
            // Skip internal thinking parts (Gemini 2.5+ sets "thought": true)
            if (!part["thought"].toBool(false)) {
                QString t = part["text"].toString().trimmed();
                if (!t.isEmpty()) {
                    visibleTextParts.append(t);
                }
            }
        }
    }

    if (!toolCalls.isEmpty() && m_agentMode) {
        if (!visibleTextParts.isEmpty()) {
            emit agentLog(QString("[🤖 Gemini Agent] %1").arg(visibleTextParts.join("\n")));
        }

        if (m_currentStep >= m_maxAgentSteps) {
            // Remove the tool-call model turn we cannot fulfill and ask for final wrap-up without tools
            m_geminiHistory.removeLast();
            emit agentLog(tr("[🤖 Gemini Agent] Reached max step limit (%1). Requesting final summary...").arg(m_maxAgentSteps));
            QJsonObject wrapTurn;
            wrapTurn["role"] = "user";
            QJsonArray wrapParts;
            QJsonObject wp;
            wp["text"] = "Maximum tool steps reached. Summarize your findings so far and list any recommended next pm3> commands.";
            wrapParts.append(wp);
            wrapTurn["parts"] = wrapParts;
            m_geminiHistory.append(wrapTurn);
            sendGeminiRequest(false);
            return;
        }

        m_pendingToolCalls = toolCalls;
        m_collectedToolResults.clear();
        dispatchNextToolCall();
        return;
    }

    QString finalAnswer = visibleTextParts.join("\n\n").trimmed();
    setAgentRunning(false);
    if (finalAnswer.isEmpty()) {
        QString finishReason = candidate["finishReason"].toString();
        finalAnswer = tr("Gemini completed with no text output (finishReason: %1).").arg(finishReason);
    }
    finishAgentTurn(finalAnswer);
}

void GenAICopilot::handleOpenAIReply(const QJsonDocument &doc)
{
    QJsonArray choices = doc.object()["choices"].toArray();
    if (choices.isEmpty()) {
        setAgentRunning(false);
        QStringList cmds;
        QString fallback = solveWithBuiltinEngine(m_pendingQuery, m_pendingContext, cmds);
        emit responseReady(fallback, cmds);
        return;
    }

    QJsonObject message = choices[0].toObject()["message"].toObject();
    m_openaiHistory.append(message);
    trimHistories();

    QString contentText = message["content"].toString().trimmed();
    QJsonArray rawToolCalls = message["tool_calls"].toArray();

    if (!rawToolCalls.isEmpty() && m_agentMode) {
        if (!contentText.isEmpty()) {
            emit agentLog(QString("[🤖 Agent] %1").arg(contentText));
        }

        if (m_currentStep >= m_maxAgentSteps) {
            m_openaiHistory.removeLast();
            emit agentLog(tr("[🤖 Agent] Reached max step limit (%1). Requesting final summary...").arg(m_maxAgentSteps));
            QJsonObject wrapMsg;
            wrapMsg["role"] = "user";
            wrapMsg["content"] = "Maximum tool steps reached. Summarize your findings so far and list any recommended next pm3> commands.";
            m_openaiHistory.append(wrapMsg);
            sendOpenAIRequest(false);
            return;
        }

        m_pendingToolCalls.clear();
        m_collectedToolResults.clear();
        for (const QJsonValue &v : rawToolCalls) {
            QJsonObject tcObj = v.toObject();
            QJsonObject fnObj = tcObj["function"].toObject();
            PendingToolCall tc;
            tc.callId = tcObj["id"].toString();
            if (tc.callId.isEmpty()) {
                tc.callId = QString("openai_call_%1").arg(++m_callCounter);
            }
            tc.name = fnObj["name"].toString();
            QString argsStr = fnObj["arguments"].toString();
            QJsonDocument argsDoc = QJsonDocument::fromJson(argsStr.toUtf8());
            tc.args = argsDoc.isObject() ? argsDoc.object() : QJsonObject();
            if (!tc.name.isEmpty()) {
                m_pendingToolCalls.append(tc);
            }
        }

        if (!m_pendingToolCalls.isEmpty()) {
            dispatchNextToolCall();
            return;
        }
    }

    setAgentRunning(false);
    if (contentText.isEmpty()) {
        QStringList cmds;
        contentText = solveWithBuiltinEngine(m_pendingQuery, m_pendingContext, cmds);
        emit responseReady(contentText, cmds);
        return;
    }
    finishAgentTurn(contentText);
}

void GenAICopilot::dispatchNextToolCall()
{
    if (m_aborted) {
        setAgentRunning(false);
        return;
    }

    if (m_pendingToolCalls.isEmpty()) {
        // All tool calls in this model turn are complete -> send results back to model
        m_currentStep++;
        bool allowMoreTools = (m_currentStep < m_maxAgentSteps);

        if (m_backend == BACKEND_GEMINI) {
            QJsonObject userTurn;
            userTurn["role"] = "user";
            QJsonArray parts;
            for (const CollectedToolResult &r : m_collectedToolResults) {
                QJsonObject fnResp;
                fnResp["name"] = r.name;
                fnResp["response"] = r.response;
                if (!r.callId.isEmpty() && !r.callId.startsWith("gemini_call_")) {
                    fnResp["id"] = r.callId;
                }
                QJsonObject part;
                part["functionResponse"] = fnResp;
                parts.append(part);
            }
            userTurn["parts"] = parts;
            m_geminiHistory.append(userTurn);
            trimHistories();

            emit thinking(tr("Gemini Agent analyzing tool output (step %1/%2)...").arg(m_currentStep + 1).arg(m_maxAgentSteps));
            sendGeminiRequest(allowMoreTools);
        } else if (m_backend == BACKEND_OPENAI) {
            for (const CollectedToolResult &r : m_collectedToolResults) {
                QJsonObject toolMsg;
                toolMsg["role"] = "tool";
                toolMsg["tool_call_id"] = r.callId;
                toolMsg["content"] = QString::fromUtf8(QJsonDocument(r.response).toJson(QJsonDocument::Compact));
                m_openaiHistory.append(toolMsg);
            }
            trimHistories();

            emit thinking(tr("Agent analyzing tool output (step %1/%2)...").arg(m_currentStep + 1).arg(m_maxAgentSteps));
            sendOpenAIRequest(allowMoreTools);
        }
        return;
    }

    PendingToolCall next = m_pendingToolCalls.first();
    bool needsApproval = shouldRequireApproval(next.name, next.args);

    QString summary;
    if (next.name == "run_pm3_command") {
        QString cmd = next.args["command"].toString();
        QString reason = next.args["reason"].toString();
        summary = reason.isEmpty()
            ? QString("run_pm3_command(\"%1\")").arg(cmd)
            : QString("run_pm3_command(\"%1\") — %2").arg(cmd, reason);
    } else {
        QString compactArgs = QString::fromUtf8(QJsonDocument(next.args).toJson(QJsonDocument::Compact));
        summary = compactArgs == "{}" ? QString("%1()").arg(next.name) : QString("%1(%2)").arg(next.name, compactArgs);
    }

    emit agentLog(QString("[⚙️ Agent Step %1/%2] %3%4")
        .arg(m_currentStep + 1)
        .arg(m_maxAgentSteps)
        .arg(summary)
        .arg(needsApproval ? tr(" [awaiting approval]") : ""));
    emit thinking(tr("Agent running %1...").arg(next.name));
    emit toolCallRequested(next.callId, next.name, next.args, needsApproval);
}

void GenAICopilot::submitToolResult(const QString &callId, const QString &toolName, const QJsonObject &result)
{
    if (m_aborted || !m_agentRunning) {
        return;
    }

    if (m_pendingToolCalls.isEmpty() || m_pendingToolCalls.first().callId != callId) {
        qWarning() << "GenAICopilot: unexpected tool result for callId" << callId;
        return;
    }

    m_pendingToolCalls.removeFirst();

    emit toolResultSubmitted(callId, toolName, result);

    CollectedToolResult entry;
    entry.callId = callId;
    entry.name = toolName;
    entry.response = result;
    m_collectedToolResults.append(entry);

    dispatchNextToolCall();
}

void GenAICopilot::finishAgentTurn(const QString &finalText)
{
    QStringList extractedCmds;
    QString cleaned = extractSuggestedCommands(finalText, extractedCmds);
    emit responseReady(cleaned, extractedCmds);
}

void GenAICopilot::trimHistories()
{
    while (m_geminiHistory.size() > kMaxHistoryEntries) {
        m_geminiHistory.removeFirst();
        // Ensure we don't start on a model turn or functionResponse turn
        while (!m_geminiHistory.isEmpty()) {
            QJsonObject first = m_geminiHistory.first().toObject();
            bool isValidStart = (first["role"].toString() == "user");
            if (isValidStart) {
                QJsonArray parts = first["parts"].toArray();
                if (!parts.isEmpty() && parts[0].toObject().contains("functionResponse")) {
                    isValidStart = false;
                }
            }
            if (isValidStart) break;
            m_geminiHistory.removeFirst();
        }
    }

    while (m_openaiHistory.size() > kMaxHistoryEntries) {
        m_openaiHistory.removeFirst();
        while (!m_openaiHistory.isEmpty() && m_openaiHistory.first().toObject()["role"].toString() != "user") {
            m_openaiHistory.removeFirst();
        }
    }
}

QString GenAICopilot::extractSuggestedCommands(const QString &text, QStringList &commands)
{
    QString cleaned = text;
    static QRegularExpression cmdRegex("(?:pm3\\s*>|pm3-->|run:)\\s*([a-zA-Z0-9_\\-\\s\\.\\:\\/]+)", QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatchIterator it = cmdRegex.globalMatch(text);
    while (it.hasNext()) {
        QRegularExpressionMatch match = it.next();
        QString cmd = match.captured(1).trimmed();
        if (!cmd.isEmpty() && !commands.contains(cmd)) {
            commands.append(cmd);
        }
    }
    return cleaned;
}

QString GenAICopilot::solveWithBuiltinEngine(const QString &query, const QString &terminalContext, QStringList &suggestedCommands)
{
    QString q = query.toLower().trimmed();
    QString res;

    // 1. UID / Magic Card operations
    if (q.contains("clone") && (q.contains("em410") || q.contains("em410x") || q.contains("125k"))) {
        QRegularExpression idRegex("(?:id|--id|hex|uid)?\\s*([0-9a-fA-F]{10})");
        QRegularExpressionMatch m = idRegex.match(query);
        QString id = m.hasMatch() ? m.captured(1) : "0102030405";
        suggestedCommands << QString("lf em 410x clone --id %1").arg(id);
        res = QString(
            "### 🏷️ EM410x RFID Tag Cloning\n"
            "To clone an EM410x tag onto a writable **T5577** (or compatible) chip, ensure the blank T5577 is on the antenna and run:\n"
            "```\npm3> lf em 410x clone --id %1\n```\n"
            "- Frequency: 125 kHz\n"
            "- Modulation: ASK, Manchester encoding"
        ).arg(id);
        return res;
    }

    if (q.contains("clone") && q.contains("hid")) {
        suggestedCommands << "lf hid read" << "lf hid clone -r <RAW_HEX>";
        res = "### 🏢 HID Prox Cloning\n"
              "1. First read the source HID card:\n"
              "   ```\n   pm3> lf hid read\n   ```\n"
              "2. Note the raw hex or ID, place a blank T5577 on the coil, then write:\n"
              "   ```\n   pm3> lf hid clone -r <RAW_HEX>\n   ```";
        return res;
    }

    if (q.contains("autopwn") || (q.contains("pwn") && q.contains("mifare")) || q.contains("crack all")) {
        suggestedCommands << "hf mf autopwn";
        res = "### ⚡ Mifare Classic Auto-Pwn\n"
              "The `hf mf autopwn` automated attack attempts:\n"
              "1. **Default key dictionary attack** (`chk`)\n"
              "2. **Nested attack** for non-hardened PRNG\n"
              "3. **Hardnested attack** for hardened EV1/crypto PRNG\n"
              "4. Automatic memory dump (`dump.bin` and `dump.json`)\n\n"
              "```\npm3> hf mf autopwn\n```";
        return res;
    }

    if (q.contains("dump") && q.contains("mifare")) {
        suggestedCommands << "hf mf dump --1k";
        res = "### 💾 Dump Mifare Classic Memory\n"
              "If sector keys are already known or verified in your session:\n"
              "```\npm3> hf mf dump --1k\n```\n"
              "Use `--4k` for 4KB cards, or `--mini` for 320-byte cards.";
        return res;
    }

    if (q.contains("tune") || q.contains("antenna") || q.contains("voltage")) {
        suggestedCommands << "hw tune";
        res = "### 📡 Antenna Tuning & Voltage Diagnostics\n"
              "To check the resonant frequency and coil coupling voltage of both antennas:\n"
              "```\npm3> hw tune\n```\n"
              "- **LF Peak (125 kHz)**: Should be ~20V - 60V unloaded\n"
              "- **HF Peak (13.56 MHz)**: Should be ~15V - 35V unloaded";
        return res;
    }

    if (q.contains("magic") || q.contains("gen1a") || q.contains("csetuid") || (q.contains("change") && q.contains("uid"))) {
        QRegularExpression uidRegex("([0-9a-fA-F]{8})");
        QRegularExpressionMatch m = uidRegex.match(query);
        QString uid = m.hasMatch() ? m.captured(1) : "01020304";
        suggestedCommands << QString("hf mf csetuid %1").arg(uid);
        res = QString(
            "### 🔮 Chinese Magic Card (Gen1a) UID Writing\n"
            "Chinese Magic Cards (Gen1a) support backdoor commands to write to Block 0 without keys:\n"
            "```\npm3> hf mf csetuid %1\n```\n"
            "For direct wipe: `hf mf cwipe`."
        ).arg(uid);
        return res;
    }

    // 2. Terminal Context Analysis / explainOutput
    if (q.contains("explain") || q.contains("diagnose") || terminalContext.length() > 50) {
        if (terminalContext.contains("EM410x", Qt::CaseInsensitive)) {
            QRegularExpression emRegex("ID\\s*:\\s*([0-9A-Fa-f]{10})");
            QRegularExpressionMatch emMatch = emRegex.match(terminalContext);
            QString id = emMatch.hasMatch() ? emMatch.captured(1) : "detected tag";
            suggestedCommands << QString("lf em 410x clone --id %1").arg(id);
            res = QString(
                "### 🔍 Log Analysis: EM410x Low Frequency Tag Detected\n"
                "- **Tag Type**: EM410x (125 kHz, 64-bit Manchester)\n"
                "- **Unique ID**: `%1`\n"
                "- **Next Step**: You can clone this ID directly onto a T5577 card with:\n"
                "```\npm3> lf em 410x clone --id %1\n```"
            ).arg(id);
            return res;
        }

        if (terminalContext.contains("MIFARE Classic", Qt::CaseInsensitive) || terminalContext.contains("SAK: 08", Qt::CaseInsensitive)) {
            suggestedCommands << "hf mf autopwn" << "hf mf chk --1k";
            res = "### 🔍 Log Analysis: Mifare Classic 1K Detected\n"
                  "- **Standard**: ISO 14443-A, 13.56 MHz (SAK 08 = Classic 1K)\n"
                  "- **Vulnerabilities**: Known PRNG weakness (Nested attack susceptible)\n"
                  "- **Next Step**: Run automated credential cracking and memory dump:\n"
                  "```\npm3> hf mf autopwn\n```";
            return res;
        }

        if (terminalContext.contains("HF antenna:", Qt::CaseInsensitive) || terminalContext.contains("LF antenna:", Qt::CaseInsensitive)) {
            res = "### 🔍 Log Analysis: Antenna Tuning Results\n"
                  "Your Proxmark3 measured coil resonance voltages. When a tag is placed closely on the coil, you will observe the voltage drop slightly due to electromagnetic induction load.";
            return res;
        }
    }

    // Default intelligent assistant guidance
    suggestedCommands << "hf search" << "lf search" << "hw tune";
    res = QString(
        "### 🤖 Proxmark3 Copilot Ready\n"
        "Here are key commands for your current session:\n"
        "- 🔍 **Scan HF Card**: `pm3> hf search`\n"
        "- 🔍 **Scan LF Tag**: `pm3> lf search`\n"
        "- ⚡ **Auto-Pwn Mifare**: `pm3> hf mf autopwn`\n"
        "- 📡 **Antenna Tune**: `pm3> hw tune`\n\n"
        "You can ask natural language questions anytime, e.g.:\n"
        "- *\"how do I clone an EM410x card?\"*\n"
        "- *\"change UID to 11223344 on magic card\"*\n"
        "- *\"explain the last output\"*"
    );
    return res;
}
