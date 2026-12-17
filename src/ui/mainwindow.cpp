#include "mainwindow.h"
#include "ui_mainwindow.h"

#include <QJsonDocument>
#include <QDirIterator>
#include <QShortcut>

MainWindow::MainWindow(QWidget *parent):
    QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);

    mainSplitter = nullptr;
    consoleDrawer = nullptr;
    toggleConsoleBtn = nullptr;
    consoleCopyBtn = nullptr;
    consoleSaveBtn = nullptr;
    consoleAutoScrollBox = nullptr;
    consoleFilterEdit = nullptr;
    consoleCloseBtn = nullptr;
    consoleDrawerVisible = true;

    connectStatusBadge = nullptr;
    btnBrowseClient = nullptr;
    btnAutoDetectClient = nullptr;
    quickStopTopBtn = nullptr;
    quickPullEmvBtn = nullptr;
    quickAutoTypeCloneBtn = nullptr;
    quickAiReconBtn = nullptr;

    hwTab = nullptr;
    lfVoltageLabel = nullptr;
    lfStatusBadge = nullptr;
    hfVoltageLabel = nullptr;
    hfStatusBadge = nullptr;
    hwTuneGroupBox = nullptr;
    hwDiagGroupBox = nullptr;
    hwCardGroupBox = nullptr;

    aiAskBtn = nullptr;
    aiExplainBtn = nullptr;
    aiStopBtn = nullptr;
    aiResetBtn = nullptr;
    m_agentCmdActive = false;
    m_agentIdleTimeoutMs = 2500;
    m_agentCmdIdleTimer = new QTimer(this);
    m_agentCmdIdleTimer->setSingleShot(true);
    connect(m_agentCmdIdleTimer, &QTimer::timeout, this, &MainWindow::finishAgentCommandCapture);
    m_agentCmdHardTimer = new QTimer(this);
    m_agentCmdHardTimer->setSingleShot(true);
    connect(m_agentCmdHardTimer, &QTimer::timeout, this, &MainWindow::finishAgentCommandCapture);

    genai = new GenAICopilot(this);

    myInfo = new QAction("wh201906", this);
    currVersion = new QAction(tr("Ver: ") + QApplication::applicationVersion().section('.', 0, -2), this);
    checkUpdate = new QAction(tr("Check Update"), this);
    connect(myInfo, &QAction::triggered, [ = ]()
    {
        QDesktopServices::openUrl(QUrl("https://github.com/wh201906"));
    });
    connect(checkUpdate, &QAction::triggered, [ = ]()
    {
        QDesktopServices::openUrl(QUrl("https://github.com/wh201906/Proxmark3GUI/releases"));
    });

    QString iniPath;
    if (QFile::exists("/home/kali/Proxmark3GUI/GUIsettings.ini")) {
        iniPath = "/home/kali/Proxmark3GUI/GUIsettings.ini";
    } else if (QFileInfo(QCoreApplication::applicationDirPath()).isWritable()) {
        iniPath = QCoreApplication::applicationDirPath() + "/GUIsettings.ini";
    } else {
        QString cfgDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        QDir().mkpath(cfgDir);
        iniPath = cfgDir + "/GUIsettings.ini";
    }
    settings = new QSettings(iniPath, QSettings::IniFormat);
    genai->loadSettings(settings);
    connect(genai, &GenAICopilot::responseReady, this, &MainWindow::onAiResponseReady);
    connect(genai, &GenAICopilot::thinking, this, &MainWindow::onAiThinking);
    connect(genai, &GenAICopilot::agentLog, this, &MainWindow::onAiAgentLog);
    connect(genai, &GenAICopilot::agentStateChanged, this, &MainWindow::onAiAgentStateChanged);
    connect(genai, &GenAICopilot::toolCallRequested, this, &MainWindow::onAiToolCallRequested);

    pm3Thread = new QThread(this);
    connect(QApplication::instance(), &QApplication::aboutToQuit, pm3Thread, &QThread::quit);
    pm3 = new PM3Process(pm3Thread);
    connect(pm3Thread, &QThread::finished, pm3, &PM3Process::deleteLater);
    pm3Thread->start();
    pm3state = false;
    clientWorkingDir = new QDir;

    util = new Util(this);
    Util::setUI(ui);
    Util::onGotoRawTab = [this]() {
        this->showConsoleDrawer();
    };

    mifare = new Mifare(ui, util, this);
    lf = new LF(ui, util, this);
    t55xxTab = new T55xxTab(util);
    connect(lf, &LF::LFfreqConfChanged, this, &MainWindow::onLFfreqConfChanged);
    connect(t55xxTab, &T55xxTab::setParentGUIState, this, &MainWindow::setState);
    connect(t55xxTab, &T55xxTab::aiAssistRequested, this, &MainWindow::launchModuleAiAssist);

    int oldT55xxIdx = ui->funcTab->indexOf(ui->t55xxTab);
    if (oldT55xxIdx != -1) {
        ui->funcTab->removeTab(oldT55xxIdx);
    }

    emvTab = new EMVTab(util, this);
    connect(emvTab, &EMVTab::aiAssistRequested, this, &MainWindow::launchModuleAiAssist);
    agentTab = new AgentTab(genai, settings, this);
    connect(agentTab, &AgentTab::runPromptRequested, this, &MainWindow::onAgentTabPromptRequested);
    connect(agentTab, &AgentTab::runPm3CommandRequested, this, &MainWindow::onAgentTabRunPm3Command);
    connect(agentTab, &AgentTab::stopAgentRequested, this, &MainWindow::onAiStopClicked);
    connect(agentTab, &AgentTab::resetAgentRequested, this, &MainWindow::onAiResetClicked);
    connect(agentTab, &AgentTab::toolApprovalDecided, this, &MainWindow::onAgentTabApprovalDecided);

    ui->funcTab->insertTab(0, emvTab, tr("EMV Smartcard"));
    ui->funcTab->insertTab(1, agentTab, tr("🤖 AI Agent"));
    ui->funcTab->insertTab(4, t55xxTab, tr("T55xx"));

    keyEventFilter = new MyEventFilter(QEvent::KeyPress);
    resizeEventFilter = new MyEventFilter(QEvent::Resize);

    setupTopToolbar();
    setupConsoleDrawer();
    setupHardwareTab();
    setupModuleAIBars();

    QShortcut *aiShortcut = new QShortcut(QKeySequence("Ctrl+K"), this);
    connect(aiShortcut, &QShortcut::activated, this, [this]() {
        if (agentTab) {
            ui->funcTab->setCurrentWidget(agentTab);
            agentTab->focusInput();
        }
    });

    portSearchTimer = new QTimer(this);
    portSearchTimer->setInterval(2000);
    connect(portSearchTimer, &QTimer::timeout, this, &MainWindow::on_portSearchTimer_timeout);
    portSearchTimer->start();

    contextMenu = new QMenu();
    QAction* openAgentAct = new QAction(tr("🤖 Open Gemini Agent (Ctrl+K)"), this);
    connect(openAgentAct, &QAction::triggered, this, [this]() {
        if (agentTab) {
            ui->funcTab->setCurrentWidget(agentTab);
            agentTab->focusInput();
        }
    });
    contextMenu->addAction(openAgentAct);
    QAction* toggleConsoleAct = new QAction(tr("Toggle Console (Ctrl+`)"), this);
    connect(toggleConsoleAct, &QAction::triggered, this, &MainWindow::toggleConsoleDrawer);
    contextMenu->addAction(toggleConsoleAct);
    contextMenu->addSeparator();
    contextMenu->addAction(myInfo);
    currVersion->setEnabled(false);
    contextMenu->addAction(currVersion);
    contextMenu->addAction(checkUpdate);
}

MainWindow::~MainWindow()
{
    emit killPM3();
    if(pm3Thread)
    {
        pm3Thread->quit();
        pm3Thread->wait(2000);
    }
    delete ui;
}

void MainWindow::loadConfig()
{
    QString filename = ui->Set_Client_configFileBox->currentData().toString();
    if(filename == "(ext)")
        filename = ui->Set_Client_configPathEdit->text();
    qDebug() << "config file:" << filename;
    QFile configList(filename);
    if(!configList.open(QFile::ReadOnly | QFile::Text))
    {
        QMessageBox::information(this, tr("Info"), tr("Failed to load config file"));
        return;
    }

    QByteArray configData = configList.readAll();
    QJsonDocument configJson(QJsonDocument::fromJson(configData));
    mifare->setConfigMap(configJson.object()["mifare classic"].toObject().toVariantMap());
    lf->setConfigMap(configJson.object()["lf"].toObject().toVariantMap());
    t55xxTab->setConfigMap(configJson.object()["t55xx"].toObject().toVariantMap());
}

void MainWindow::initUI() // will be called by main.app
{
    ui->retranslateUi(this);
    uiInit();
    signalInit();
    setState(false);
    dockInit();
    setupGenAISettings();
    ui->funcTab->setCurrentIndex(0);
    resize(1400, 880);
}

// ******************** basic functions ********************

void MainWindow::on_portSearchTimer_timeout()
{
    QStringList newPortList; // for actural port name
    QStringList newPortNameList; // for display name
    const QString hint = " *";

    foreach(const QSerialPortInfo &info, QSerialPortInfo::availablePorts())
    {
//        qDebug() << info.isNull() << info.portName() << info.description() << info.serialNumber() << info.manufacturer();
        if(!info.isNull())
        {
            QString idString = (info.description() + info.serialNumber() + info.manufacturer()).toLower();
            QString portName = info.portName();

            newPortList << portName;
            if(info.hasVendorIdentifier() && info.hasProductIdentifier())
            {
                quint16 vid = info.vendorIdentifier();
                quint16 pid = info.productIdentifier();
                if(vid == 0x9AC4 && pid == 0x4B8F)
                    portName += hint;
                else if(vid == 0x2D2D && pid == 0x504D)
                    portName += hint;
            }
            else if(idString.contains("proxmark") || idString.contains("iceman"))
                portName += hint;
            newPortNameList << portName;
        }
    }
    if(newPortList != portList) // update PM3_portBox when available ports changed
    {
        portList = newPortList;
        ui->PM3_portBox->clear();
        int selectId = -1;
        for(int i = 0; i < portList.size(); i++)
        {
            ui->PM3_portBox->addItem(newPortNameList[i], newPortList[i]);
            if(selectId == -1 && newPortNameList[i].endsWith(hint))
                selectId = i;
        }
        if(selectId != -1)
            ui->PM3_portBox->setCurrentIndex(selectId);
    }
}

void MainWindow::on_PM3_connectButton_clicked()
{
    qDebug() << "Main:" << QThread::currentThread();

    const QComboBox* portBox = ui->PM3_portBox;
    QString port;
    if(portBox->currentText() == portBox->itemText(portBox->currentIndex()))
        // in the list
        port = portBox->currentData().toString();
    else
        // not in the list
        port = portBox->currentText();
    qDebug() << "port:" << port;
    QString startArgs = ui->Set_Client_startArgsEdit->text();
    QString clientPath = ui->PM3_pathBox->currentText();
    QFileInfo clientFile(clientPath);
    bool clientExist = false;

    QStringList extList = {""};
#ifdef Q_OS_WIN
    if(clientFile.suffix().isEmpty())
    {
        QString pathExt = QProcessEnvironment::systemEnvironment().value("pathext");
        extList += pathExt.split(";", Qt::SkipEmptyParts);
        if(extList.size() == 1)
            extList += ".exe";
    }
#endif
    for(const QString& ext : extList)
    {
        QFileInfo executable(clientFile.filePath() + ext);
        if(executable.isFile())
        {
            clientExist = true;
            break;
        }
    }

    if(!clientExist)
    {
        QMessageBox::information(this, tr("Info"), tr("The client path is invalid"), QMessageBox::Ok);
        return;
    }

    // on RRG repo, if no port is specified, the client will search the available port
    if(port == "" && startArgs.contains("<port>")) // has <port>, no port
    {
        QMessageBox::information(this, tr("Info"), tr("Plz choose a port first"), QMessageBox::Ok);
        return;
    }

    if(!startArgs.contains("<port>")) // no <port>
        port = ""; // a symbol

    QString fullPort = port;
#ifndef Q_OS_WIN
    if (!fullPort.isEmpty() && !fullPort.startsWith("/dev/") && !startArgs.contains("/dev/<port>")) {
        fullPort = "/dev/" + fullPort;
    }
#endif

    QStringList args = startArgs.replace("<port>", fullPort).split(' ');
    addClientPath(clientPath);

    QProcess envSetProcess;
    QString envScriptPath = ui->Set_Client_envScriptEdit->text();
    if(envScriptPath.contains("<client dir>"))
        envScriptPath.replace("<client dir>", clientFile.absoluteDir().absolutePath());

    QFileInfo envScript(envScriptPath);
    if(envScript.exists())
    {
        qDebug() << envScript.absoluteFilePath();
        // use the shell session to keep the environment then read it
#ifdef Q_OS_WIN
        // cmd /c "<path>">>nul && set
        envSetProcess.start("cmd", {}, QProcess::Unbuffered | QProcess::ReadWrite | QProcess::Text);
        envSetProcess.write(QString("\"" + envScript.absoluteFilePath() + "\">>nul\n").toLatin1());
        envSetProcess.waitForReadyRead(10000);
        envSetProcess.readAll();
        envSetProcess.write("set\n");
#else
        // need implementation(or test if space works)
        // sh -c '. "<path>">>/dev/null && env'
        envSetProcess.start("sh", QStringList() << "-c" << (". \"" + envScript.absoluteFilePath() + "\" >/dev/null 2>&1 && env"));
#endif
        envSetProcess.waitForReadyRead(10000);
        QString envSetResult = QString(envSetProcess.readAll());
        clientEnv = envSetResult.split("\n", Qt::SkipEmptyParts);
        if(clientEnv.size() > 2) // the first element is "set" and the last element is the current path
        {
            clientEnv.removeFirst();
            clientEnv.removeLast();
            emit setProcEnv(&clientEnv);
        }
//      qDebug() << "Get Env List" << clientEnv;
    }
    else
        clientEnv.clear();

    clientWorkingDir->setPath(QApplication::applicationDirPath());
    qDebug() << clientWorkingDir->absolutePath();
    clientWorkingDir->mkpath(ui->Set_Client_workingDirEdit->text());
    qDebug() << clientWorkingDir->absolutePath();
    clientWorkingDir->cd(ui->Set_Client_workingDirEdit->text());
    qDebug() << clientWorkingDir->absolutePath();
    emit setWorkingDir(clientWorkingDir->absolutePath());

    loadConfig();
    emit connectPM3(clientPath, args);
    if(port != "" && !keepClientActive)
        emit setSerialListener(port, true);
    else if(!keepClientActive)
        emit setSerialListener(false);

    envSetProcess.kill();
}

void MainWindow::onPM3ErrorOccurred(QProcess::ProcessError error)
{
    qDebug() << "PM3 Error:" << error << pm3->errorString();
    if(error == QProcess::FailedToStart)
        QMessageBox::information(this, tr("Info"), tr("Failed to start the client") + "\n" + pm3->errorString());
}

void MainWindow::onPM3HWConnectFailed()
{
    QMessageBox::information(this, tr("Info"), tr("Failed to connect to the hardware"));
}

void MainWindow::onPM3StateChanged(bool st, const QString& info)
{
    pm3state = st;
    setState(st);
    updateConnectionBadge(st, info);
    if (agentTab) agentTab->setPm3Connected(st, info);
    if(st == true)
    {
        portSearchTimer->stop();
        setStatusBar(PM3VersionBar, info);
        setStatusBar(connectStatusBar, tr("Connected"));
        if (quickStopTopBtn) quickStopTopBtn->setEnabled(true);
        if (quickPullEmvBtn) quickPullEmvBtn->setEnabled(true);
        if (emvTab) emvTab->onPM3Connected();
    }
    else
    {
        portSearchTimer->start();
        setStatusBar(PM3VersionBar, "");
        setStatusBar(connectStatusBar, tr("Not Connected"));
        if (quickStopTopBtn) quickStopTopBtn->setEnabled(false);
        if (quickPullEmvBtn) quickPullEmvBtn->setEnabled(false);
        if (m_agentCmdActive) {
            finishAgentCommandCapture();
        }
    }
}

void MainWindow::on_PM3_disconnectButton_clicked()
{
    emit killPM3();
    emit setSerialListener(false);
}

void MainWindow::refreshOutput(const QString& output)
{
    static QRegularExpression lfTuneRegex("LF antenna:\\s*([0-9.]+)\\s*V(?:\\s*@\\s*([0-9.]+)\\s*kHz)?", QRegularExpression::CaseInsensitiveOption);
    static QRegularExpression hfTuneRegex("HF antenna:\\s*([0-9.]+)\\s*V(?:\\s*@\\s*([0-9.]+)\\s*MHz)?", QRegularExpression::CaseInsensitiveOption);

    QRegularExpressionMatch lfMatch = lfTuneRegex.match(output);
    if (lfMatch.hasMatch() && lfVoltageLabel != nullptr) {
        QString volt = lfMatch.captured(1);
        QString freq = lfMatch.captured(2);
        double v = volt.toDouble();
        lfVoltageLabel->setText(QString("<b style='font-size: 15pt; color: %1;'>%2 V</b> %3")
            .arg(v >= 20.0 ? "#00e676" : (v >= 10.0 ? "#ffb74d" : "#ff5252"))
            .arg(volt)
            .arg(freq.isEmpty() ? "@ 125 kHz" : "@ " + freq + " kHz"));
        lfStatusBadge->setText(v >= 20.0 ? tr("● Optimal Resonance") : (v >= 10.0 ? tr("● Weak Resonance") : tr("● Very Low / Detuned")));
        lfStatusBadge->setStyleSheet(v >= 20.0 ? "color: #00e676; font-weight: bold;" : (v >= 10.0 ? "color: #ffb74d; font-weight: bold;" : "color: #ff5252; font-weight: bold;"));
    }

    QRegularExpressionMatch hfMatch = hfTuneRegex.match(output);
    if (hfMatch.hasMatch() && hfVoltageLabel != nullptr) {
        QString volt = hfMatch.captured(1);
        QString freq = hfMatch.captured(2);
        double v = volt.toDouble();
        hfVoltageLabel->setText(QString("<b style='font-size: 15pt; color: %1;'>%2 V</b> %3")
            .arg(v >= 15.0 ? "#00e676" : (v >= 8.0 ? "#ffb74d" : "#ff5252"))
            .arg(volt)
            .arg(freq.isEmpty() ? "@ 13.56 MHz" : "@ " + freq + " MHz"));
        hfStatusBadge->setText(v >= 15.0 ? tr("● Optimal Resonance") : (v >= 8.0 ? tr("● Weak Resonance") : tr("● Very Low / Detuned")));
        hfStatusBadge->setStyleSheet(v >= 15.0 ? "color: #00e676; font-weight: bold;" : (v >= 8.0 ? "color: #ffb74d; font-weight: bold;" : "color: #ff5252; font-weight: bold;"));
    }

    outputBuffer.append(output);
    int lastNewline = outputBuffer.lastIndexOf('\n');
    if (lastNewline == -1) {
        if (outputBuffer.length() < 256) return;
        lastNewline = outputBuffer.length() - 1;
    }

    QString toProcess = outputBuffer.left(lastNewline + 1);
    outputBuffer = outputBuffer.mid(lastNewline + 1);

    static QRegularExpression ansiRegex("\x1B\\[[0-9;]*[a-zA-Z]");
    QStringList lines = toProcess.split('\n');

    QTextCursor cursor = ui->Raw_outputEdit->textCursor();
    cursor.movePosition(QTextCursor::End);

    for (int i = 0; i < lines.size(); ++i) {
        QString line = lines[i];
        if (i == lines.size() - 1 && line.isEmpty()) break;

        line.remove(ansiRegex);

        QTextCharFormat fmt;
        fmt.setFontFamilies(QStringList{ui->Raw_outputEdit->font().family()});
        fmt.setFontPointSize(ui->Raw_outputEdit->font().pointSize());

        QString trimmed = line.trimmed();
        if (trimmed.startsWith("[+]")) {
            fmt.setForeground(QColor("#00E676"));
            fmt.setFontWeight(QFont::Bold);
        } else if (trimmed.startsWith("[!]")) {
            fmt.setForeground(QColor("#FF5252"));
            fmt.setFontWeight(QFont::Bold);
        } else if (trimmed.startsWith("[-]")) {
            fmt.setForeground(QColor("#FFB74D"));
            fmt.setFontWeight(QFont::DemiBold);
        } else if (trimmed.startsWith("[?]")) {
            fmt.setForeground(QColor("#40C4FF"));
            fmt.setFontWeight(QFont::DemiBold);
        } else if (trimmed.startsWith("[=]")) {
            fmt.setForeground(QColor("#80D8FF"));
            fmt.setFontWeight(QFont::Bold);
        } else if (trimmed.startsWith("[🤖 GenAI Copilot]") || trimmed.startsWith("[🤖")) {
            fmt.setForeground(QColor("#E040FB"));
            fmt.setFontWeight(QFont::Bold);
        } else if (trimmed.startsWith("[⚙️ Agent") || trimmed.startsWith("[⚙️")) {
            fmt.setForeground(QColor("#FFD740"));
            fmt.setFontWeight(QFont::Bold);
        } else if (trimmed.startsWith("[⚠️")) {
            fmt.setForeground(QColor("#FFAB40"));
            fmt.setFontWeight(QFont::Bold);
        } else if (trimmed.startsWith("[💡 Suggested Command]") || trimmed.startsWith("[💡")) {
            fmt.setForeground(QColor("#00E5FF"));
            fmt.setFontWeight(QFont::Bold);
        } else if (trimmed.startsWith("###")) {
            fmt.setForeground(QColor("#FFD54F"));
            fmt.setFontWeight(QFont::Bold);
        } else if (trimmed.startsWith("#db#")) {
            fmt.setForeground(QColor("#78909C"));
        } else if (trimmed.startsWith("pm3 -->") || trimmed.contains("pm3 -->")) {
            fmt.setForeground(QColor("#64FFDA"));
            fmt.setFontWeight(QFont::Bold);
        } else {
            fmt.setForeground(QColor("#ECEFF1"));
        }

        cursor.insertText(line + "\n", fmt);
    }

    if (consoleAutoScrollBox == nullptr || consoleAutoScrollBox->isChecked()) {
        ui->Raw_outputEdit->verticalScrollBar()->setValue(
            ui->Raw_outputEdit->verticalScrollBar()->maximum()
        );
    }
}

void MainWindow::on_stopButton_clicked()
{
    if(!pm3state)
        on_PM3_disconnectButton_clicked();
    else
    {
        on_PM3_disconnectButton_clicked();
        for(int i = 0; i < 10; i++)
        {
            util->delay(200);
            if(!pm3state)
                break;
        }
        emit reconnectPM3();
        emit setSerialListener(!keepClientActive);
    }
}
// *********************************************************

// ******************** raw command ********************

void MainWindow::on_Raw_CMDEdit_textChanged(const QString &arg1)
{
    stashedCMDEditText = arg1;
}

void MainWindow::on_Raw_sendCMDButton_clicked()
{
    QString cmd = ui->Raw_CMDEdit->text().trimmed();
    if(cmd.startsWith("?") || cmd.startsWith("ai ", Qt::CaseInsensitive) || cmd.startsWith("ai:", Qt::CaseInsensitive) ||
       cmd.startsWith("genai ", Qt::CaseInsensitive) || cmd.startsWith("gemini ", Qt::CaseInsensitive) ||
       cmd.startsWith("agent ", Qt::CaseInsensitive) || cmd.compare("/reset", Qt::CaseInsensitive) == 0)
    {
        QString query = cmd;
        if(query.startsWith("?")) query = query.mid(1).trimmed();
        else if(query.startsWith("ai ", Qt::CaseInsensitive)) query = query.mid(3).trimmed();
        else if(query.startsWith("ai:", Qt::CaseInsensitive)) query = query.mid(3).trimmed();
        else if(query.startsWith("genai ", Qt::CaseInsensitive)) query = query.mid(6).trimmed();
        else if(query.startsWith("gemini ", Qt::CaseInsensitive)) query = query.mid(7).trimmed();
        else if(query.startsWith("agent ", Qt::CaseInsensitive)) query = query.mid(6).trimmed();

        refreshCMD(cmd);
        ui->Raw_CMDEdit->clear();

        if(query.compare("/reset", Qt::CaseInsensitive) == 0 || query.compare("reset", Qt::CaseInsensitive) == 0 || query.compare("clear", Qt::CaseInsensitive) == 0) {
            onAiResetClicked();
            return;
        }
        if(query.compare("stop", Qt::CaseInsensitive) == 0) {
            onAiStopClicked();
            return;
        }

        QString promptDisplay = QString("\n[🤖 Gemini Agent] %1\n").arg(query);
        refreshOutput(promptDisplay);

        QString context = ui->Raw_outputEdit->toPlainText().right(2000);
        genai->ask(query, context);
        return;
    }

    util->execCMD(ui->Raw_CMDEdit->text());
    refreshCMD(ui->Raw_CMDEdit->text());
}

void MainWindow::on_Raw_clearOutputButton_clicked()
{
    ui->Raw_outputEdit->clear();
}

void MainWindow::on_Raw_CMDHistoryBox_stateChanged(int arg1)
{
    if(arg1 == Qt::Checked)
    {
        ui->Raw_CMDHistoryWidget->setVisible(true);
        ui->Raw_clearHistoryButton->setVisible(true);
        ui->Raw_CMDHistoryBox->setText(tr("History:"));
    }
    else
    {
        ui->Raw_CMDHistoryWidget->setVisible(false);
        ui->Raw_clearHistoryButton->setVisible(false);
        ui->Raw_CMDHistoryBox->setText("");
    }
}

void MainWindow::on_Raw_clearHistoryButton_clicked()
{
    ui->Raw_CMDHistoryWidget->clear();
}

void MainWindow::on_Raw_CMDHistoryWidget_itemDoubleClicked(QListWidgetItem *item)
{
    ui->Raw_CMDEdit->setText(item->text());
    ui->Raw_CMDEdit->setFocus();
}

void MainWindow::sendMSG() // send command when pressing Enter
{
    if(ui->Raw_CMDEdit->hasFocus())
        on_Raw_sendCMDButton_clicked();
}


void MainWindow::refreshCMD(const QString& cmd)
{
    ui->Raw_CMDEdit->blockSignals(true);
    ui->Raw_CMDEdit->setText(cmd);
    if(cmd != "" && (ui->Raw_CMDHistoryWidget->count() == 0 || ui->Raw_CMDHistoryWidget->item(ui->Raw_CMDHistoryWidget->count() - 1)->text() != cmd))
        ui->Raw_CMDHistoryWidget->addItem(cmd);
    stashedCMDEditText = cmd;
    stashedIndex = -1;
    ui->Raw_CMDEdit->blockSignals(false);
}

void MainWindow::on_Raw_keyPressed(QObject* obj_addr, QEvent& event)
{
    if(event.type() == QEvent::KeyPress)
    {
        QKeyEvent& keyEvent = static_cast<QKeyEvent&>(event);
        if(obj_addr == ui->Raw_CMDEdit)
        {
            if(keyEvent.key() == Qt::Key_Up)
            {
                if(stashedIndex > 0)
                    stashedIndex--;
                else if(stashedIndex == -1)
                    stashedIndex = ui->Raw_CMDHistoryWidget->count() - 1;
            }
            else if(keyEvent.key() == Qt::Key_Down)
            {
                if(stashedIndex < ui->Raw_CMDHistoryWidget->count() - 1 && stashedIndex != -1)
                    stashedIndex++;
                else if(stashedIndex == ui->Raw_CMDHistoryWidget->count() - 1)
                    stashedIndex = -1;
            }
            if(keyEvent.key() == Qt::Key_Up || keyEvent.key() == Qt::Key_Down)
            {
                ui->Raw_CMDEdit->blockSignals(true);
                if(stashedIndex == -1)
                    ui->Raw_CMDEdit->setText(stashedCMDEditText);
                else
                    ui->Raw_CMDEdit->setText(ui->Raw_CMDHistoryWidget->item(stashedIndex)->text());
                ui->Raw_CMDEdit->blockSignals(false);
            }
        }
        else if(obj_addr == ui->Raw_outputEdit)
        {
            if(keyEvent.key() == Qt::Key_Up || keyEvent.key() == Qt::Key_Down)
                ui->Raw_CMDEdit->setFocus();
        }
    }
}
// *****************************************************

// ******************** mifare ********************
void MainWindow::on_MF_keyWidget_resized(QObject* obj_addr, QEvent& event)
{
    if(obj_addr == ui->MF_keyWidget && event.type() == QEvent::Resize)
    {
        QTableWidget* widget = (QTableWidget*)obj_addr;
        int keyItemWidth = widget->width();
        keyItemWidth -= widget->verticalScrollBar()->width();
        keyItemWidth -= 2 * widget->frameWidth();
        keyItemWidth -= widget->horizontalHeader()->sectionSize(0);
        widget->horizontalHeader()->resizeSection(1, keyItemWidth / 2);
        widget->horizontalHeader()->resizeSection(2, keyItemWidth / 2);
    }
}

void MainWindow::MF_onMFCardTypeChanged(int id, bool st)
{
    MFCardTypeBtnGroup->blockSignals(true);
    qDebug() << id << MFCardTypeBtnGroup->checkedId();
    if(!st)
    {
        int result;
        if(id > MFCardTypeBtnGroup->checkedId()) // id is specified in uiInit() with a proper order, so I can compare the size by id.
        {
            result = QMessageBox::question(this, tr("Info"), tr("Some of the data and key will be cleared.") + "\n" + tr("Continue?"), QMessageBox::Yes | QMessageBox::No);
        }
        else
        {
            result = QMessageBox::Yes;
        }
        if(result == QMessageBox::Yes)
        {
            qDebug() << "Yes";
            mifare->setCardType(MFCardTypeBtnGroup->checkedId());
            MF_widgetReset();
            mifare->data_syncWithDataWidget();
            mifare->data_syncWithKeyWidget();
        }
        else
        {
            qDebug() << "No";
            MFCardTypeBtnGroup->button(id)->setChecked(true);
        }
    }
    MFCardTypeBtnGroup->blockSignals(false);
}

void MainWindow::on_MF_selectAllBox_stateChanged(int arg1)
{
    ui->MF_dataWidget->blockSignals(true);
    ui->MF_selectAllBox->blockSignals(true);
    ui->MF_selectTrailerBox->blockSignals(true);
    if(arg1 == Qt::PartiallyChecked)
    {
        ui->MF_selectAllBox->setTristate(false);
        ui->MF_selectAllBox->setCheckState(Qt::Checked);
    }
    for(int i = 0; i < mifare->cardType.block_size; i++)
    {
        ui->MF_dataWidget->item(i, 1)->setCheckState(ui->MF_selectAllBox->checkState());
    }
    for(int i = 0; i < mifare->cardType.sector_size; i++)
    {
        ui->MF_dataWidget->item(mifare->cardType.blks[i], 0)->setCheckState(ui->MF_selectAllBox->checkState());
    }
    ui->MF_selectTrailerBox->setCheckState(ui->MF_selectAllBox->checkState());
    ui->MF_dataWidget->blockSignals(false);
    ui->MF_selectAllBox->blockSignals(false);
    ui->MF_selectTrailerBox->blockSignals(false);
}


void MainWindow::on_MF_selectTrailerBox_stateChanged(int arg1)
{
    int selectedSubBlocks = 0;

    ui->MF_dataWidget->blockSignals(true);
    ui->MF_selectAllBox->blockSignals(true);
    ui->MF_selectTrailerBox->blockSignals(true);
    if(arg1 == Qt::PartiallyChecked)
    {
        ui->MF_selectTrailerBox->setTristate(false);
        ui->MF_selectTrailerBox->setCheckState(Qt::Checked);
    }
    for(int i = 0; i < mifare->cardType.sector_size; i++)
    {
        ui->MF_dataWidget->item(mifare->cardType.blks[i] + mifare->cardType.blk[i] - 1, 1)->setCheckState(ui->MF_selectTrailerBox->checkState());
        selectedSubBlocks = 0;
        for(int j = 0; j < mifare->cardType.blk[i]; j++)
        {
            if(ui->MF_dataWidget->item(j + mifare->cardType.blks[i], 1)->checkState() == Qt::Checked)
                selectedSubBlocks++;
        }
        if(selectedSubBlocks == 0)
        {
            ui->MF_dataWidget->item(mifare->cardType.blks[i], 0)->setCheckState(Qt::Unchecked);
        }
        else if(selectedSubBlocks == mifare->cardType.blk[i])
        {
            ui->MF_dataWidget->item(mifare->cardType.blks[i], 0)->setCheckState(Qt::Checked);
        }
        else
        {
            ui->MF_dataWidget->item(mifare->cardType.blks[i], 0)->setCheckState(Qt::PartiallyChecked);
        }
    }

    ui->MF_dataWidget->blockSignals(false);
    ui->MF_selectAllBox->blockSignals(false);
    ui->MF_selectTrailerBox->blockSignals(false);
}


void MainWindow::on_MF_data2KeyButton_clicked()
{
    mifare->data_data2Key();
}

void MainWindow::on_MF_key2DataButton_clicked()
{
    mifare->data_key2Data();
}

void MainWindow::on_MF_fillKeysButton_clicked()
{
    mifare->data_fillKeys();
}

void MainWindow::on_MF_trailerDecoderButton_clicked()
{
    decDialog = new MF_trailerDecoderDialog(this);
    decDialog->show();
}

void MainWindow::on_MF_dataWidget_itemChanged(QTableWidgetItem *item)
{
    ui->MF_dataWidget->blockSignals(true);
    ui->MF_selectAllBox->blockSignals(true);
    ui->MF_selectTrailerBox->blockSignals(true);
    if(item->column() == 0)
    {
        int selectedSectors = 0;
        for(int i = 0; i < mifare->cardType.blk[Mifare::data_b2s(item->row())]; i++)
        {
            ui->MF_dataWidget->item(i + item->row(), 1)->setCheckState(item->checkState());
            qDebug() << i << mifare->cardType.blk[item->row()] << i + item->row() << ui->MF_dataWidget->item(i + item->row(), 1)->text();
        }
        for(int i = 0; i < mifare->cardType.sector_size; i++)
        {
            if(ui->MF_dataWidget->item(mifare->cardType.blks[i], 0)->checkState() == Qt::Checked)
            {
                selectedSectors++;
            }
        }
        if(selectedSectors == 0)
        {
            ui->MF_selectAllBox->setCheckState(Qt::Unchecked);
            ui->MF_selectTrailerBox->setCheckState(Qt::Unchecked);
        }
        else if(selectedSectors == mifare->cardType.sector_size)
        {
            ui->MF_selectAllBox->setCheckState(Qt::Checked);
            ui->MF_selectTrailerBox->setCheckState(Qt::Checked);
        }
        else
        {
            ui->MF_selectAllBox->setCheckState(Qt::PartiallyChecked);
            ui->MF_selectTrailerBox->setCheckState(Qt::PartiallyChecked);
        }
    }
    else if(item->column() == 1)
    {
        int selectedSubBlocks = 0;
        int selectedBlocks = 0;
        int selectedTrailers = 0;

        for(int i = 0; i < mifare->cardType.block_size; i++)
        {
            if(ui->MF_dataWidget->item(i, 1)->checkState() == Qt::Checked)
                selectedBlocks++;
        }
        for(int i = 0; i < mifare->cardType.blk[Mifare::data_b2s(item->row())]; i++)
        {
            if(ui->MF_dataWidget->item(i + mifare->cardType.blks[Mifare::data_b2s(item->row())], 1)->checkState() == Qt::Checked)
                selectedSubBlocks++;
        }
        for(int i = 0; i < mifare->cardType.sector_size; i++)
        {
            int targetBlock = mifare->cardType.blks[i] + mifare->cardType.blk[i] - 1;
            if(ui->MF_dataWidget->item(targetBlock, 1)->checkState() == Qt::Checked)
                selectedTrailers++;
        }
        if(selectedBlocks == 0)
        {
            ui->MF_selectAllBox->setCheckState(Qt::Unchecked);
        }
        else if(selectedBlocks == mifare->cardType.block_size)
        {
            ui->MF_selectAllBox->setCheckState(Qt::Checked);
        }
        else
        {
            ui->MF_selectAllBox->setCheckState(Qt::PartiallyChecked);
        }
        if(selectedSubBlocks == 0)
        {
            ui->MF_dataWidget->item(mifare->cardType.blks[Mifare::data_b2s(item->row())], 0)->setCheckState(Qt::Unchecked);
        }
        else if(selectedSubBlocks == mifare->cardType.blk[Mifare::data_b2s(item->row())])
        {
            ui->MF_dataWidget->item(mifare->cardType.blks[Mifare::data_b2s(item->row())], 0)->setCheckState(Qt::Checked);
        }
        else
        {
            ui->MF_dataWidget->item(mifare->cardType.blks[Mifare::data_b2s(item->row())], 0)->setCheckState(Qt::PartiallyChecked);
        }
        if(selectedTrailers == 0)
        {
            ui->MF_selectTrailerBox->setCheckState(Qt::Unchecked);
        }
        else if(selectedTrailers == mifare->cardType.sector_size)
        {
            ui->MF_selectTrailerBox->setCheckState(Qt::Checked);
        }
        else
        {
            ui->MF_selectTrailerBox->setCheckState(Qt::PartiallyChecked);
        }
    }
    else if(item->column() == 2)
    {
        QString data = item->text().remove(" ").toUpper();
        if(data == "" || mifare->data_isDataValid(data) == Mifare::DATA_NOSPACE)
        {
            mifare->data_setData(item->row(), data);
        }
        else
        {
            QMessageBox::information(this, tr("Info"), tr("Data must consists of 32 Hex symbols(Whitespace is allowed)"));
        }
        mifare->data_syncWithDataWidget(false, item->row());
    }
    ui->MF_dataWidget->blockSignals(false);
    ui->MF_selectAllBox->blockSignals(false);
    ui->MF_selectTrailerBox->blockSignals(false);
}

void MainWindow::on_MF_keyWidget_itemChanged(QTableWidgetItem *item)
{
    if(item->column() == 1)
    {
        QString key = item->text().remove(" ").toUpper();
        if(key == "" || mifare->data_isKeyValid(key))
        {
            mifare->data_setKey(item->row(), Mifare::KEY_A, key);
        }
        else
        {
            QMessageBox::information(this, tr("Info"), tr("Key must consists of 12 Hex symbols(Whitespace is allowed)"));
        }
        mifare->data_syncWithKeyWidget(false, item->row(), Mifare::KEY_A);
    }
    else if(item->column() == 2)
    {
        QString key = item->text().remove(" ").toUpper();
        if(key == "" || mifare->data_isKeyValid(key))
        {
            mifare->data_setKey(item->row(), Mifare::KEY_B, key);
        }
        else
        {
            QMessageBox::information(this, tr("Info"), tr("Key must consists of 12 Hex symbols(Whitespace is allowed)"));
        }
        mifare->data_syncWithKeyWidget(false, item->row(), Mifare::KEY_B);
    }
}

void MainWindow::on_MF_File_loadButton_clicked()
{
    QString title = "";
    QString filename = "";
    if(ui->MF_File_dataButton->isChecked())
    {
        title = tr("Plz select the data file:");
        filename = QFileDialog::getOpenFileName(this, title, "./", tr("Binary Data Files(*.bin *.dump)") + ";;" + tr("Text Data Files(*.txt *.eml)") + ";;" + tr("All Files(*.*)"));
        qDebug() << filename;
        if(filename != "")
        {
            if(!mifare->data_loadDataFile(filename))
            {
                QMessageBox::information(this, tr("Info"), tr("Failed to open") + "\n" + filename);
            }
        }
    }
    else if(ui->MF_File_keyButton->isChecked())
    {
        title = tr("Plz select the key file:");
        filename = QFileDialog::getOpenFileName(this, title, "./", tr("Binary Key Files(*.bin *.dump)") + ";;" + tr("All Files(*.*)"));
        qDebug() << filename;
        if(filename != "")
        {
            if(!mifare->data_loadKeyFile(filename))
            {
                QMessageBox::information(this, tr("Info"), tr("Failed to open") + "\n" + filename);
            }
        }
    }

}

void MainWindow::on_MF_File_saveButton_clicked()
{

    QString title = "";
    QString filename = "";
    QString selectedType = "";
    QString defaultName = mifare->data_getUID();
    if(defaultName != "")
        defaultName += "_";
    defaultName += QDateTime::currentDateTime().toString("yyyy-MM-dd-hh-mm-ss");

    if(ui->MF_File_dataButton->isChecked())
    {
        title = tr("Plz select the location to save data file:");
        filename = QFileDialog::getSaveFileName(this, title, "./data_" + defaultName, tr("Binary Data Files(*.bin *.dump)") + ";;" + tr("Text Data Files(*.txt *.eml)"), &selectedType);
        qDebug() << filename;
        if(filename != "")
        {
            if(!mifare->data_saveDataFile(filename, selectedType == tr("Binary Data Files(*.bin *.dump)")))
            {
                QMessageBox::information(this, tr("Info"), tr("Failed to save to") + "\n" + filename);
            }
        }
    }
    else if(ui->MF_File_keyButton->isChecked())
    {
        title = tr("Plz select the location to save key file:");
        filename = QFileDialog::getSaveFileName(this, title, "./key_" + defaultName, tr("Binary Key Files(*.bin *.dump)"), &selectedType);
        qDebug() << filename;
        if(filename != "")
        {
            if(!mifare->data_saveKeyFile(filename, selectedType == tr("Binary Key Files(*.bin *.dump)")))
            {
                QMessageBox::information(this, tr("Info"), tr("Failed to save to") + "\n" + filename);
            }
        }
    }
    qDebug() << filename << selectedType;
}

void MainWindow::on_MF_File_clearButton_clicked()
{
    if(ui->MF_File_keyButton->isChecked())
    {
        mifare->data_clearKey();
        mifare->data_syncWithKeyWidget();
    }
    else if(ui->MF_File_dataButton->isChecked())
    {
        mifare->data_clearData();
        mifare->data_syncWithDataWidget();
    }
}

void MainWindow::on_MF_Attack_infoButton_clicked()
{
    mifare->info();
}

void MainWindow::on_MF_Attack_chkButton_clicked()
{
    setState(false);
    mifare->chk();
    setState(true);
}

void MainWindow::on_MF_Attack_nestedButton_clicked()
{
    setState(false);
    mifare->nested();
    setState(true);
}

void MainWindow::on_MF_Attack_hardnestedButton_clicked()
{
    mifare->hardnested();
}

void MainWindow::on_MF_RW_readSelectedButton_clicked()
{
    setState(false);
    mifare->readSelected(Mifare::TARGET_MIFARE);
    setState(true);
}

void MainWindow::on_MF_RW_readBlockButton_clicked()
{
    setState(false);
    mifare->readOne(Mifare::TARGET_MIFARE);
    setState(true);
}

void MainWindow::on_MF_RW_writeBlockButton_clicked()
{
    setState(false);
    mifare->writeOne();
    setState(true);
}

void MainWindow::on_MF_RW_writeSelectedButton_clicked()
{
    setState(false);
    mifare->writeSelected(Mifare::TARGET_MIFARE);
    setState(true);
}

void MainWindow::on_MF_RW_dumpButton_clicked()
{
    mifare->dump();
}

void MainWindow::on_MF_RW_restoreButton_clicked()
{
    mifare->restore();
}

void MainWindow::on_MF_UID_readSelectedButton_clicked()
{
    setState(false);
    mifare->readSelected(Mifare::TARGET_UID);
    setState(true);
}

void MainWindow::on_MF_UID_readBlockButton_clicked()
{
    setState(false);
    mifare->readOne(Mifare::TARGET_UID);
    setState(true);
}

void MainWindow::on_MF_UID_writeSelectedButton_clicked()
{
    setState(false);
    mifare->writeSelected(Mifare::TARGET_UID);
    setState(true);
}

void MainWindow::on_MF_UID_writeBlockButton_clicked()
{
    setState(false);
    mifare->writeOne(Mifare::TARGET_UID);
    setState(true);
}

void MainWindow::on_MF_UID_wipeButton_clicked()
{
    mifare->wipeC();
}

void MainWindow::on_MF_UID_aboutUIDButton_clicked()
{
    QString msg;
    msg += tr("    Normally, the Block 0 of a typical Mifare card, which contains the UID, is locked during the manufacture. Users cannot write anything to Block 0 or set a new UID to a normal Mifare card.") + "\n";
    msg += tr("    Chinese Magic Cards(aka UID Cards) are some special cards whose Block 0 are writeable. And you can change UID by writing to it.") + "\n";
    msg += "\n";
    msg += tr("There are two versions of Chinese Magic Cards, the Gen1 and the Gen2.") + "\n";
    msg += tr("    Gen1:") + "\n" + tr("    also called UID card in China. It responses to some backdoor commands so you can access any blocks without password. The Proxmark3 has a bunch of related commands(csetblk, cgetblk, ...) to deal with this type of card, and my GUI also support these commands.") + "\n";
    msg += tr("    Gen2:") + "\n" + tr("    doesn't response to the backdoor commands, which means that a reader cannot detect whether it is a Chinese Magic Card or not by sending backdoor commands.") + "\n";
    msg += "\n";
    msg += tr("There are some types of Chinese Magic Card Gen2.") + "\n";
    msg += tr("    CUID Card:") + "\n" + tr("    the Block 0 is writeable, you can write to this block repeatedly by normal wrbl command.") + "\n";
    msg += tr("    (hf mf wrbl 0 A FFFFFFFFFFFF <the data you want to write>)") + "\n";
    msg += tr("    FUID Card:") + "\n" + tr("    you can only write to Block 0 once. After that, it seems like a typical Mifare card(Block 0 cannot be written to).") + "\n";
    msg += tr("    (some readers might try changing the Block 0, which could detect the CUID Card. In that case, you should use FUID card.)") + "\n";
    msg += tr("    UFUID Card:") + "\n" + tr("    It behaves like a CUID card(or UID card? I'm not sure) before you send some special command to lock it. Once it is locked, you cannot change its Block 0(just like a typical Mifare card).") + "\n";
    msg += "\n";
    msg += tr("    Seemingly, these Chinese Magic Cards are more easily to be compromised by Nested Attack(it takes little time to get an unknown key).") + "\n";
    QMessageBox::information(this, tr("About UID Card"), msg);
}

void MainWindow::on_MF_UID_setParaButton_clicked()
{
    setState(false);
    mifare->setParameterC();
    setState(true);
}

void MainWindow::on_MF_UID_lockButton_clicked()
{
    mifare->lockC();
}

void MainWindow::on_MF_Sim_readSelectedButton_clicked()
{
    setState(false);
    mifare->readSelected(Mifare::TARGET_EMULATOR);
    setState(true);
}

void MainWindow::on_MF_Sim_writeSelectedButton_clicked()
{
    setState(false);
    mifare->writeSelected(Mifare::TARGET_EMULATOR);
    setState(true);
}

void MainWindow::on_MF_Sim_clearButton_clicked()
{
    mifare->wipeE();
}

void MainWindow::on_MF_Sim_simButton_clicked()
{
    mifare->simulate();
}

void MainWindow::on_MF_Sniff_loadButton_clicked() // use a tmp file to support complicated path
{
    QString title = "";
    QString filename = "";
    QString defaultExtension;
    QDir clientTracePath;

    if(Util::getClientType() == Util::CLIENTTYPE_OFFICIAL)
        defaultExtension = ".trc";
    else if(Util::getClientType() == Util::CLIENTTYPE_ICEMAN)
        defaultExtension = ".trace";

    QString userTraceSavePath = mifare->getTraceSavePath();
    if(userTraceSavePath.isEmpty())
        clientTracePath = *clientWorkingDir;
    else
        clientTracePath = QDir(userTraceSavePath); // For v4.16717 and later

    title = tr("Plz select the trace file:");
    filename = QFileDialog::getOpenFileName(this, title, clientTracePath.absolutePath(), tr("Trace Files") + "(*" + defaultExtension + ")" + ";;" + tr("All Files(*.*)"));
    qDebug() << filename;
    if(filename != "")
    {
        QString tmpFile = "tmp" + QString::number(QDateTime::currentSecsSinceEpoch()) + defaultExtension;
        if(QFile::copy(filename, clientTracePath.absolutePath() + "/" + tmpFile))
        {
            mifare->loadSniff(tmpFile);
            util->delay(3000);
            QFile::remove(clientTracePath.absolutePath() + "/" + tmpFile);
        }
        else
        {
            QMessageBox::information(this, tr("Info"), tr("Failed to open") + "\n" + filename);
        }
    }
}

void MainWindow::on_MF_Sniff_saveButton_clicked()
{
    QString title = "";
    QString filename = "";
    QString defaultExtension;
    QDir clientTracePath;

    if(Util::getClientType() == Util::CLIENTTYPE_OFFICIAL)
        defaultExtension = ".trc";
    else if(Util::getClientType() == Util::CLIENTTYPE_ICEMAN)
        defaultExtension = ".trace";

    QString userTraceSavePath = mifare->getTraceSavePath();
    if(userTraceSavePath.isEmpty())
        clientTracePath = *clientWorkingDir;
    else
        clientTracePath = QDir(userTraceSavePath); // For v4.16717 and later

    title = tr("Plz select the location to save trace file:");
    filename = QFileDialog::getSaveFileName(this, title, clientTracePath.absolutePath(), tr("Trace Files") + "(*" + defaultExtension + ")");
    qDebug() << filename;
    if(filename != "")
    {
        QString tmpFile = "tmp" + QString::number(QDateTime::currentSecsSinceEpoch()) + defaultExtension;
        mifare->saveSniff(tmpFile);
        for(int i = 0; i < 100; i++)
        {
            util->delay(100);
            if(QFile::exists(clientTracePath.absolutePath() + "/" + tmpFile))
                break;
        }
        // filename is not empty -> the user has chosen to overwrite the existing file
        if(QFile::exists(filename))
            QFile::remove(filename);
        if(!QFile::copy(clientTracePath.absolutePath() + "/" + tmpFile, filename))
        {
            QMessageBox::information(this, tr("Info"), tr("Failed to save to") + "\n" + filename);
        }
        QFile::remove(clientTracePath.absolutePath() + "/" + tmpFile);
    }

}

void MainWindow::on_MF_Sniff_sniffButton_clicked()
{
    setState(false);
    mifare->sniff();
    setState(true);
}

void MainWindow::on_MF_14aSniff_snoopButton_clicked()
{
    setState(false);
    mifare->sniff14a();
    setState(true);
}

void MainWindow::on_MF_Sniff_listButton_clicked()
{
    mifare->list();
}

void MainWindow::MF_widgetReset()
{
    int secs = mifare->cardType.sector_size;
    int blks = mifare->cardType.block_size;
    ui->MF_RW_blockBox->clear();
    ui->MF_keyWidget->setRowCount(secs);
    ui->MF_dataWidget->setRowCount(blks);

    ui->MF_dataWidget->blockSignals(true);
    ui->MF_keyWidget->blockSignals(true);
    ui->MF_selectAllBox->blockSignals(true);
    ui->MF_selectTrailerBox->blockSignals(true);

    for(int i = 0; i < blks; i++)
    {
        setTableItem(ui->MF_dataWidget, i, 0, "");
        setTableItem(ui->MF_dataWidget, i, 1, QString::number(i));
        ui->MF_dataWidget->item(i, 1)->setCheckState(Qt::Checked);
        setTableItem(ui->MF_dataWidget, i, 2, "");
        ui->MF_RW_blockBox->addItem(QString::number(i));
    }

    QColor evenSecBg(22, 23, 29);
    QColor oddSecBg(28, 30, 38);
    QColor trailerBg(18, 42, 68);
    QColor trailerFg(64, 196, 255);
    QColor block0Bg(50, 36, 10);
    QColor block0Fg(255, 183, 77);

    for(int i = 0; i < secs; i++)
    {
        setTableItem(ui->MF_keyWidget, i, 0, QString::number(i));
        setTableItem(ui->MF_keyWidget, i, 1, "");
        setTableItem(ui->MF_keyWidget, i, 2, "");

        QColor secBg = (i % 2 == 0) ? evenSecBg : oddSecBg;
        for (int c = 0; c < 3; c++) {
            if (ui->MF_keyWidget->item(i, c)) {
                ui->MF_keyWidget->item(i, c)->setBackground(secBg);
            }
        }

        int startBlk = mifare->cardType.blks[i];
        int numBlks = mifare->cardType.blk[i];
        int trailerBlk = startBlk + numBlks - 1;

        setTableItem(ui->MF_dataWidget, startBlk, 0, QString::number(i));
        ui->MF_dataWidget->item(startBlk, 0)->setCheckState(Qt::Checked);

        for (int b = startBlk; b <= trailerBlk; b++) {
            for (int c = 0; c < 3; c++) {
                if (ui->MF_dataWidget->item(b, c)) {
                    ui->MF_dataWidget->item(b, c)->setBackground(secBg);
                }
            }
        }

        if (ui->MF_dataWidget->item(trailerBlk, 2)) {
            ui->MF_dataWidget->item(trailerBlk, 2)->setBackground(trailerBg);
            ui->MF_dataWidget->item(trailerBlk, 2)->setForeground(trailerFg);
            QFont f = ui->MF_dataWidget->item(trailerBlk, 2)->font();
            f.setBold(true);
            ui->MF_dataWidget->item(trailerBlk, 2)->setFont(f);
            ui->MF_dataWidget->item(trailerBlk, 2)->setToolTip(
                QString(tr("Sector %1 Trailer [Block %2]: Key A (6B) | Access Bits (4B) | Key B (6B)")).arg(i).arg(trailerBlk));
        }
    }

    if (ui->MF_dataWidget->item(0, 2)) {
        ui->MF_dataWidget->item(0, 2)->setBackground(block0Bg);
        ui->MF_dataWidget->item(0, 2)->setForeground(block0Fg);
        QFont f = ui->MF_dataWidget->item(0, 2)->font();
        f.setBold(true);
        ui->MF_dataWidget->item(0, 2)->setFont(f);
        ui->MF_dataWidget->item(0, 2)->setToolTip(tr("Block 0: Manufacturer Data & UID (Read-only on standard cards; writable on magic cards)"));
    }

    ui->MF_selectAllBox->setCheckState(Qt::Checked);
    ui->MF_selectTrailerBox->setCheckState(Qt::Checked);

    ui->MF_dataWidget->blockSignals(false);
    ui->MF_keyWidget->blockSignals(false);
    ui->MF_selectAllBox->blockSignals(false);
    ui->MF_selectTrailerBox->blockSignals(false);
}
// ************************************************


// ******************** other ********************

void MainWindow::uiInit()
{
    connect(ui->Raw_CMDEdit, &QLineEdit::returnPressed, this, &MainWindow::sendMSG);
    ui->Raw_CMDEdit->installEventFilter(keyEventFilter);
    connect(keyEventFilter, &MyEventFilter::eventHappened, this, &MainWindow::on_Raw_keyPressed);
    ui->MF_keyWidget->installEventFilter(resizeEventFilter);
    connect(resizeEventFilter, &MyEventFilter::eventHappened, this, &MainWindow::on_MF_keyWidget_resized);
    ui->Raw_outputEdit->installEventFilter(keyEventFilter);

    connectStatusBar = new QLabel(this);
    programStatusBar = new QLabel(this);
    PM3VersionBar = new QLabel(this);
    stopButton = new QPushButton(this);
    setStatusBar(connectStatusBar, tr("Not Connected"));
    setStatusBar(programStatusBar, tr("Idle"));
    setStatusBar(PM3VersionBar, "");
    stopButton->setText(tr("Stop"));
    ui->statusbar->addPermanentWidget(PM3VersionBar, 1);
    ui->statusbar->addPermanentWidget(connectStatusBar, 1);
    ui->statusbar->addPermanentWidget(programStatusBar, 1);
    ui->statusbar->addPermanentWidget(stopButton);

    ui->MF_dataWidget->setColumnWidth(0, 55);
    ui->MF_dataWidget->setColumnWidth(1, 55);

    ui->MF_keyWidget->setColumnWidth(0, 45);

    MF_widgetReset();
    MFCardTypeBtnGroup = new QButtonGroup(this);
    MFCardTypeBtnGroup->addButton(ui->MF_Type_miniButton, 0);
    MFCardTypeBtnGroup->addButton(ui->MF_Type_1kButton, 1);
    MFCardTypeBtnGroup->addButton(ui->MF_Type_2kButton, 2);
    MFCardTypeBtnGroup->addButton(ui->MF_Type_4kButton, 4);
    connect(MFCardTypeBtnGroup, &QButtonGroup::idToggled, this, &MainWindow::MF_onMFCardTypeChanged);

    ui->MF_keyWidget->installEventFilter(this);
    ui->MF_dataWidget->installEventFilter(this);

    ui->Set_UI_Theme_nameBox->addItem(tr("Modern Dark (Default)"), "modern_dark");
    ui->Set_UI_Theme_nameBox->addItem(tr("(None)"), "(none)");
    ui->Set_UI_Theme_nameBox->addItem(tr("Dark"), "qdss_dark");
    ui->Set_UI_Theme_nameBox->addItem(tr("Light"), "qdss_light");

    settings->beginGroup("UI_grpbox_preference");

    QStringList boxNames = settings->allKeys();
    QGroupBox * boxptr;
    foreach(QString name, boxNames)
    {
        boxptr = this->findChild<QGroupBox*>(name);
        if(boxptr == nullptr)
            continue;
        if(settings->value(name, true).toBool())
        {
            boxptr->setMaximumHeight(16777215);
            boxptr->setChecked(true);
        }
        else
        {
            boxptr->setMaximumHeight(20);
            boxptr->setChecked(false);
        }
    }
    settings->endGroup();

    loadClientPathList();

    ui->Set_Client_GUIWorkingDirLabel->setText(QDir::currentPath());

    settings->beginGroup("Client_Args");
#ifdef Q_OS_WIN
    ui->Set_Client_startArgsEdit->setText(settings->value("args", "<port> -f").toString());
#else
    ui->Set_Client_startArgsEdit->setText(settings->value("args", "/dev/<port> -f").toString());
#endif
    settings->endGroup();

    settings->beginGroup("Client_forceButtonsEnabled");
    keepButtonsEnabled = settings->value("state", false).toBool();
    settings->endGroup();
    ui->Set_Client_forceEnabledBox->setChecked(keepButtonsEnabled);

    // the disconnect detection doesn't work well on Linux/macOS
    // So it should be disabled on these platforms
    // https://github.com/wh201906/Proxmark3GUI/issues/22
    // #22, #26, #40, #41
    settings->beginGroup("Client_keepClientActive");
#ifdef Q_OS_WIN
    keepClientActive = settings->value("state", false).toBool();
#else
    keepClientActive = settings->value("state", true).toBool();
#endif
    settings->endGroup();
    ui->Set_Client_keepClientActiveBox->setChecked(keepClientActive);

    QDir configFiles(":/config/");
    configFiles.setSorting(QDir::Name);
    const QFileInfoList configFileList = configFiles.entryInfoList();
    ui->Set_Client_configFileBox->blockSignals(true);
    for(const auto& file : configFileList)
    {
        ui->Set_Client_configFileBox->addItem(file.fileName(), file.filePath());
    }

    // Use the last one as the default one
    ui->Set_Client_configFileBox->setCurrentIndex(ui->Set_Client_configFileBox->count() - 1);
    ui->Set_Client_configFileBox->addItem(tr("External file"), "(ext)");

    int configId = -1;
    settings->beginGroup("Client_Env");
    ui->Set_Client_envScriptEdit->setText(settings->value("scriptPath").toString());
    ui->Set_Client_workingDirEdit->setText(settings->value("workingDir", "../data").toString());
    configId = ui->Set_Client_configFileBox->findData(settings->value("configFile"));
    ui->Set_Client_configPathEdit->setText(settings->value("extConfigFilePath", "config.json").toString());
    settings->endGroup();
    if(configId != -1)
        ui->Set_Client_configFileBox->setCurrentIndex(configId);
    ui->Set_Client_configFileBox->blockSignals(false);
    on_Set_Client_configFileBox_currentIndexChanged(ui->Set_Client_configFileBox->currentIndex());

    // setValue() will trigger valueChanged()
    // setValue(settings->value()) will create a nested group
    // call endGroup() before apply the value
    settings->beginGroup("UI");
    int opacity = settings->value("Opacity", 100).toInt();
    int themeId = ui->Set_UI_Theme_nameBox->findData(settings->value("Theme_Name", "(none)").toString());
    settings->endGroup();
    ui->Set_UI_Opacity_Box->setValue(opacity);
    ui->Set_UI_Theme_nameBox->setCurrentIndex((themeId == -1) ? 0 : themeId);

    settings->beginGroup("UI");
    // QApplication::font() might return wrong result
    // If fonts are not specified in config file, don't touch them.
    QString tmpFontName;
    int tmpFontSize;
    bool fontValid = false, dataFontValid = false, CMDFontValid = false;
    tmpFontName = settings->value("Font_Name", "").toString();
    tmpFontSize = settings->value("Font_Size", -1).toInt();
    if(!tmpFontName.isEmpty() && tmpFontSize != -1 && tmpFontName == QFont(tmpFontName).family())
    {
        ui->Set_UI_Font_nameBox->setCurrentFont(QFont(tmpFontName));
        ui->Set_UI_Font_sizeBox->setValue(tmpFontSize);
        fontValid = true;
    }
    // The default font should be the same as MF_dataWidget's and MF_keyWidget's.
    tmpFontName = settings->value("DataFont_Name", "Consolas").toString();
    tmpFontSize = settings->value("DataFont_Size", 12).toInt();
    if(!tmpFontName.isEmpty() && tmpFontSize != -1 && tmpFontName == QFont(tmpFontName).family())
    {
        ui->Set_UI_DataFont_nameBox->setCurrentFont(QFont(tmpFontName));
        ui->Set_UI_DataFont_sizeBox->setValue(tmpFontSize);
        dataFontValid = true;
    }
    tmpFontName = settings->value("CMDFont_Name", "").toString();
    tmpFontSize = settings->value("CMDFont_Size", -1).toInt();
    if(!tmpFontName.isEmpty() && tmpFontSize != -1 && tmpFontName == QFont(tmpFontName).family())
    {
        ui->Set_UI_CMDFont_nameBox->setCurrentFont(QFont(tmpFontName));
        ui->Set_UI_CMDFont_sizeBox->setValue(tmpFontSize);
        CMDFontValid = true;
    }
    settings->endGroup();

    if(fontValid)
        on_Set_UI_Font_setButton_clicked();
    if(dataFontValid)
        on_Set_UI_DataFont_setButton_clicked();
    if(CMDFontValid)
        on_Set_UI_CMDFont_setButton_clicked();

    ui->MF_RW_keyTypeBox->addItem("A", Mifare::KEY_A);
    ui->MF_RW_keyTypeBox->addItem("B", Mifare::KEY_B);

    on_Raw_CMDHistoryBox_stateChanged(Qt::Unchecked);

}

void MainWindow::signalInit()
{
    connect(pm3, &PM3Process::newOutput, util, &Util::processOutput);
    connect(pm3, &PM3Process::changeClientType, util, &Util::setClientType);
    connect(util, &Util::refreshOutput, this, &MainWindow::refreshOutput);
    connect(util, &Util::refreshOutput, this, &MainWindow::onAgentPm3RawOutput);

    connect(this, &MainWindow::connectPM3, pm3, &PM3Process::connectPM3);
    connect(this, &MainWindow::reconnectPM3, pm3, &PM3Process::reconnectPM3);
    connect(pm3, &PM3Process::PM3StatedChanged, this, &MainWindow::onPM3StateChanged);
    connect(pm3, &PM3Process::PM3StatedChanged, util, &Util::setRunningState);
    connect(pm3, &PM3Process::errorOccurred, this, &MainWindow::onPM3ErrorOccurred);
    connect(pm3, &PM3Process::HWConnectFailed, this, &MainWindow::onPM3HWConnectFailed);
    connect(this, &MainWindow::killPM3, pm3, &PM3Process::killPM3);
    connect(this, &MainWindow::setProcEnv, pm3, &PM3Process::setProcEnv);
    connect(this, &MainWindow::setWorkingDir, pm3, &PM3Process::setWorkingDir);
    connect(this, QOverload<bool>::of(&MainWindow::setSerialListener), pm3, QOverload<bool>::of(&PM3Process::setSerialListener));
    connect(this, QOverload<const QString&, bool>::of(&MainWindow::setSerialListener), pm3, QOverload<const QString&, bool>::of(&PM3Process::setSerialListener));

    connect(util, &Util::write, pm3, &PM3Process::write);

    connect(ui->MF_typeGroupBox, &QGroupBox::clicked, this, &MainWindow::on_GroupBox_clicked);
    connect(ui->MF_fileGroupBox, &QGroupBox::clicked, this, &MainWindow::on_GroupBox_clicked);
    connect(ui->MF_RWGroupBox, &QGroupBox::clicked, this, &MainWindow::on_GroupBox_clicked);
    connect(ui->MF_normalGroupBox, &QGroupBox::clicked, this, &MainWindow::on_GroupBox_clicked);
    connect(ui->MF_UIDGroupBox, &QGroupBox::clicked, this, &MainWindow::on_GroupBox_clicked);
    connect(ui->MF_simGroupBox, &QGroupBox::clicked, this, &MainWindow::on_GroupBox_clicked);
    connect(ui->MF_sniffGroupBox, &QGroupBox::clicked, this, &MainWindow::on_GroupBox_clicked);

    connect(stopButton, &QPushButton::clicked, this, &MainWindow::on_stopButton_clicked);

    connect(ui->Set_UI_Opacity_slider, &QSlider::valueChanged, ui->Set_UI_Opacity_Box, &QSpinBox::setValue);
}

void MainWindow::setStatusBar(QLabel * target, const QString& text)
{
    if(target == PM3VersionBar)
        target->setText(tr("HW Version:") + text);
    else if(target == connectStatusBar)
        target->setText(tr("PM3:") + text);
    else if(target == programStatusBar)
        target->setText(tr("State:") + text);
}

void MainWindow::setTableItem(QTableWidget * widget, int row, int column, const QString& text)
{
    if(widget->item(row, column) == nullptr)
        widget->setItem(row, column, new QTableWidgetItem());
    widget->item(row, column)->setText(text);
}

bool MainWindow::eventFilter(QObject * watched, QEvent * event) // drag support
{
    if(event->type() == QEvent::DragEnter)
    {
        QDragEnterEvent* dragEvent = static_cast<QDragEnterEvent*>(event);
        dragEvent->acceptProposedAction();
        return true;
    }
    else if(event->type() == QEvent::Drop)
    {
        QDropEvent* dropEvent = static_cast<QDropEvent*>(event);
        if(watched == ui->MF_keyWidget)
        {
            const QMimeData* mime = dropEvent->mimeData();
            if(mime->hasUrls())
            {
                QList<QUrl> urls = mime->urls();
                if(urls.length() == 1)
                {
                    mifare->data_loadKeyFile(urls[0].toLocalFile());
                    return true;
                }
            }
        }
        else if(watched == ui->MF_dataWidget)
        {
            const QMimeData* mime = dropEvent->mimeData();
            if(mime->hasUrls())
            {
                QList<QUrl> urls = mime->urls();
                if(urls.length() == 1)
                {
                    mifare->data_loadDataFile(urls[0].toLocalFile());
                    return true;
                }
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::setState(bool st)
{
    if(!st && pm3state)
    {
        setStatusBar(programStatusBar, tr("Running"));
    }
    else
    {
        setStatusBar(programStatusBar, tr("Idle"));
    }
    setButtonsEnabled(st || keepButtonsEnabled);
}

void MainWindow::setButtonsEnabled(bool st)
{
    ui->MF_attackGroupBox->setEnabled(st);
    ui->MF_normalGroupBox->setEnabled(st);
    ui->MF_UIDGroupBox->setEnabled(st);
    ui->MF_simGroupBox->setEnabled(st);
    ui->MF_sniffGroupBox->setEnabled(st);
    ui->Raw_CMDEdit->setEnabled(st);
    ui->Raw_sendCMDButton->setEnabled(st);
    ui->LF_LFconfigGroupBox->setEnabled(st);
    ui->LF_operationGroupBox->setEnabled(st);
    if (quickPullEmvBtn) quickPullEmvBtn->setEnabled(st);
    if (hwTuneGroupBox) hwTuneGroupBox->setEnabled(st);
    if (hwDiagGroupBox) hwDiagGroupBox->setEnabled(st);
    if (hwCardGroupBox) hwCardGroupBox->setEnabled(st);
}

void MainWindow::on_GroupBox_clicked(bool checked)
{
    QGroupBox* box = dynamic_cast<QGroupBox*>(sender());

    settings->beginGroup("UI_grpbox_preference");
    if(checked)
    {
        box->setMaximumHeight(16777215);
        settings->setValue(box->objectName(), true);
    }
    else
    {
        box->setMaximumHeight(20);
        settings->setValue(box->objectName(), false);
    }
    settings->endGroup();
}

void MainWindow::addClientPath(const QString& path)
{
    m_clientPathList.removeAll(path);
    m_clientPathList.prepend(path);
    while(m_clientPathList.size() > 32) // the maximum count of path items
        m_clientPathList.removeLast();
    // sync to the storage
    saveClientPathList();
    // sync to the UI
    loadClientPathList();
}

void MainWindow::loadClientPathList()
{
    m_clientPathList.clear();
    settings->beginGroup("Client_Path");
    int len = settings->beginReadArray("pathList");
    settings->endArray();
    if(settings->contains("path") && len == 0)
    {
        qDebug() << "Using old client path storage";
        m_clientPathList += settings->value("path", "proxmark3").toString();
    }
    else
    {
        int arrayLen = settings->beginReadArray("pathList");
        for(int i = 0; i < arrayLen; i++)
        {
            settings->setArrayIndex(i);
            QString path = settings->value("path").toString();
            if(!path.isEmpty())
                m_clientPathList += path;
        }
        settings->endArray();
    }
    settings->endGroup();

    ui->PM3_pathBox->clear();
    for(const QString& clientPath : qAsConst(m_clientPathList))
        ui->PM3_pathBox->addItem(clientPath);

    // Automatically detect and populate client binaries from system PATH and common dirs
    autoDetectClientPaths(false);
}

void MainWindow::autoDetectClientPaths(bool notifyUser)
{
    QStringList candidates;

    // 1. Search system PATH for proxmark3 and pm3 binaries
    QString fromPathPm3 = QStandardPaths::findExecutable("proxmark3");
    if (!fromPathPm3.isEmpty()) candidates << fromPathPm3;

    QString fromPathShort = QStandardPaths::findExecutable("pm3");
    if (!fromPathShort.isEmpty()) candidates << fromPathShort;

    // 2. Standard Linux / Kali / Unix locations
    QStringList knownLocations = {
        "/usr/bin/proxmark3",
        "/usr/local/bin/proxmark3",
        "/usr/bin/pm3",
        "/usr/local/bin/pm3",
        "/opt/proxmark3/client/proxmark3",
        "/opt/pm3/client/proxmark3",
        QDir::homePath() + "/proxmark3/client/proxmark3",
        QDir::homePath() + "/pm3/client/proxmark3",
        QDir::homePath() + "/.local/bin/proxmark3",
        QDir::homePath() + "/.local/bin/pm3",
        QDir::currentPath() + "/proxmark3",
        QDir::currentPath() + "/client/proxmark3"
    };

#ifdef Q_OS_WIN
    knownLocations << "C:/proxmark3/win64/proxmark3.exe"
                   << "C:/proxmark3/pm3.exe"
                   << "C:/pm3/proxmark3.exe"
                   << QDir::currentPath() + "/proxmark3.exe";
#endif

    candidates.append(knownLocations);

    int newlyAdded = 0;
    QString firstFound = "";

    for (const QString& candidate : candidates) {
        if (candidate.isEmpty()) continue;
        QFileInfo fi(candidate);
        if (fi.exists() && fi.isExecutable() && !fi.isDir()) {
            QString cleanPath = fi.canonicalFilePath();
            if (cleanPath.isEmpty()) cleanPath = fi.absoluteFilePath();

            if (firstFound.isEmpty()) {
                firstFound = cleanPath;
            }

            if (!m_clientPathList.contains(cleanPath)) {
                m_clientPathList.append(cleanPath);
                newlyAdded++;
            }
        }
    }

    if (newlyAdded > 0 || ui->PM3_pathBox->count() == 0) {
        saveClientPathList();
        ui->PM3_pathBox->blockSignals(true);
        ui->PM3_pathBox->clear();
        for (const QString& path : qAsConst(m_clientPathList)) {
            ui->PM3_pathBox->addItem(path);
        }
        if (!firstFound.isEmpty()) {
            int idx = ui->PM3_pathBox->findText(firstFound);
            if (idx != -1) {
                ui->PM3_pathBox->setCurrentIndex(idx);
            }
        }
        ui->PM3_pathBox->blockSignals(false);
    }

    if (notifyUser) {
        if (!firstFound.isEmpty()) {
            QMessageBox::information(
                this,
                tr("Client Path Detected"),
                tr("Proxmark3 client found:\n%1\n\nTotal paths configured: %2")
                    .arg(firstFound, QString::number(m_clientPathList.size()))
            );
        } else {
            QMessageBox::warning(
                this,
                tr("No Client Found"),
                tr("Could not find a valid Proxmark3 executable in system PATH or standard directories.\n\nPlease use the Browse (📁) button to select your proxmark3 binary.")
            );
        }
    }
}

void MainWindow::onBrowseClientClicked()
{
    QString initialDir = "/usr/bin";
    if (ui->PM3_pathBox->count() > 0) {
        QFileInfo fi(ui->PM3_pathBox->currentText());
        if (fi.exists()) initialDir = fi.absolutePath();
    }

    QString selected = QFileDialog::getOpenFileName(
        this,
        tr("Select Proxmark3 Client Executable"),
        initialDir,
#ifdef Q_OS_WIN
        tr("Executable (*.exe);;All Files (*)")
#else
        tr("Executable (proxmark3 pm3 *);;All Files (*)")
#endif
    );

    if (!selected.isEmpty()) {
        addClientPath(selected);
    }
}

void MainWindow::onAutoDetectClientClicked()
{
    autoDetectClientPaths(true);
}

void MainWindow::saveClientPathList()
{
    settings->beginGroup("Client_Path");
    if(settings->contains("path"))
    {
        qDebug() << "Upgrading client path storage";
        QString oldPath = settings->value("path").toString();
        if(!oldPath.isEmpty() && !m_clientPathList.contains(oldPath))
            m_clientPathList.append(oldPath);
        settings->remove("path");
    }

    settings->beginWriteArray("pathList");
    for(int i = 0; i < m_clientPathList.size(); i++)
    {
        settings->setArrayIndex(i);
        settings->setValue("path", m_clientPathList[i]);
    }
    settings->endArray();
    settings->endGroup();
}
// ***********************************************



void MainWindow::on_MF_Attack_darksideButton_clicked()
{
    setState(false);
    mifare->darkside();
    setState(true);
}

void MainWindow::on_Set_Client_startArgsEdit_editingFinished()
{
    settings->beginGroup("Client_Args");
    settings->setValue("args", ui->Set_Client_startArgsEdit->text());
    settings->endGroup();
}

void MainWindow::on_Set_Client_forceEnabledBox_stateChanged(int arg1)
{
    settings->beginGroup("Client_forceButtonsEnabled");
    keepButtonsEnabled = (arg1 == Qt::Checked);
    settings->setValue("state", keepButtonsEnabled);
    settings->endGroup();
    if(keepButtonsEnabled)
        setButtonsEnabled(true);
}

void MainWindow::on_Set_UI_setLanguageButton_clicked()
{
    Util::chooseLanguage(settings, this);
}

void MainWindow::on_PM3_refreshPortButton_clicked()
{
    on_portSearchTimer_timeout();
}

void MainWindow::on_Set_Client_envScriptEdit_editingFinished()
{
    settings->beginGroup("Client_Env");
    settings->setValue("scriptPath", ui->Set_Client_envScriptEdit->text());
    settings->endGroup();
}

void MainWindow::on_Set_Client_workingDirEdit_editingFinished()
{
    settings->beginGroup("Client_Env");
    settings->setValue("workingDir", ui->Set_Client_workingDirEdit->text());
    settings->endGroup();
}


void MainWindow::on_Set_Client_configPathEdit_editingFinished()
{
    settings->beginGroup("Client_Env");
    settings->setValue("extConfigFilePath", ui->Set_Client_configPathEdit->text());
    settings->endGroup();
}

void MainWindow::on_Set_Client_keepClientActiveBox_stateChanged(int arg1)
{
    settings->beginGroup("Client_keepClientActive");
    keepClientActive = (arg1 == Qt::Checked);
    settings->setValue("state", keepClientActive);
    settings->endGroup();
    emit setSerialListener(!keepClientActive);
}

void MainWindow::on_LF_LFConf_freqSlider_valueChanged(int value)
{
    onLFfreqConfChanged(value, true);
}

void MainWindow::onLFfreqConfChanged(int divisor, bool isCustomized)
{
    ui->LF_LFConf_freqDivisorBox->blockSignals(true);
    ui->LF_LFConf_freqSlider->blockSignals(true);

    if(isCustomized)
        ui->LF_LFConf_freqOtherButton->setChecked(true);
    else if(divisor == 95)
        ui->LF_LFConf_freq125kButton->setChecked(true);
    else if(divisor == 88)
        ui->LF_LFConf_freq134kButton->setChecked(true);
    ui->LF_LFConf_freqLabel->setText(tr("Actural Freq: ") + QString("%1kHz").arg(LF::divisor2Freq(divisor), 0, 'f', 3));
    ui->LF_LFConf_freqDivisorBox->setValue(divisor);
    ui->LF_LFConf_freqSlider->setValue(divisor);

    ui->LF_LFConf_freqDivisorBox->blockSignals(false);
    ui->LF_LFConf_freqSlider->blockSignals(false);
}

void MainWindow::on_LF_LFConf_freqDivisorBox_valueChanged(int arg1)
{
    onLFfreqConfChanged(arg1, true);
}

void MainWindow::on_LF_LFConf_freq125kButton_clicked()
{
    onLFfreqConfChanged(95, false);
}

void MainWindow::on_LF_LFConf_freq134kButton_clicked()
{
    onLFfreqConfChanged(88, false);
}

void MainWindow::on_LF_Op_searchButton_clicked()
{
    setState(false);
    lf->search();
    setState(true);
}

void MainWindow::on_LF_Op_readButton_clicked()
{
    setState(false);
    lf->read();
    setState(true);
}

void MainWindow::on_LF_Op_tuneButton_clicked()
{
    setState(false);
    lf->tune();
    setState(true);
}

void MainWindow::on_LF_Op_sniffButton_clicked()
{
    setState(false);
    lf->sniff();
    setState(true);
}

void MainWindow::dockInit()
{
    // Keeping funcTab as the clean modern tabbed interface with collapsible console drawer below.
}

void MainWindow::contextMenuEvent(QContextMenuEvent *event)
{
    contextMenu->exec(event->globalPos());
}

void MainWindow::on_LF_LFConf_getButton_clicked()
{
    setState(false);
    lf->getLFConfig();
    setState(true);
}

void MainWindow::on_LF_LFConf_setButton_clicked()
{
    LF::LFConfig config;
    setState(false);
    config.divisor = ui->LF_LFConf_freqDivisorBox->value();
    config.bitsPerSample = ui->LF_LFConf_bitsPerSampleBox->value();
    config.decimation = ui->LF_LFConf_decimationBox->value();
    config.averaging = ui->LF_LFConf_averagingBox->isChecked();
    config.triggerThreshold = ui->LF_LFConf_thresholdBox->value();
    config.samplesToSkip = ui->LF_LFConf_skipsBox->value();
    lf->setLFConfig(config);
    Util::gotoRawTab();
    setState(true);
}

void MainWindow::on_LF_LFConf_resetButton_clicked()
{
    setState(false);
    lf->resetLFConfig();
    setState(true);
}

void MainWindow::on_Set_Client_configFileBox_currentIndexChanged(int index)
{
    ui->Set_Client_configPathEdit->setVisible(ui->Set_Client_configFileBox->itemData(index).toString() == "(ext)");
    settings->beginGroup("Client_Env");
    settings->setValue("configFile", ui->Set_Client_configFileBox->currentData());
    settings->endGroup();
}


void MainWindow::on_Set_UI_Opacity_Box_valueChanged(int arg1)
{
    ui->Set_UI_Opacity_slider->blockSignals(true);
    ui->Set_UI_Opacity_slider->setValue(arg1);
    setWindowOpacity(arg1 / 100.0);
    settings->beginGroup("UI");
    settings->setValue("Opacity", ui->Set_UI_Opacity_Box->value());
    settings->endGroup();
    ui->Set_UI_Opacity_slider->blockSignals(false);
}


void MainWindow::on_Set_UI_Theme_setButton_clicked()
{
    QString themeName = ui->Set_UI_Theme_nameBox->currentData().toString();
    settings->beginGroup("UI");
    settings->setValue("Theme_Name", themeName);
    settings->endGroup();

    if (themeName == "modern_dark" || themeName.isEmpty()) {
        qApp->setStyleSheet(getModernDarkStyle());
    } else if (themeName == "qdss_dark") {
        QFile file(":/qdarkstyle/dark/darkstyle.qss");
        if (file.open(QFile::ReadOnly | QFile::Text)) {
            QTextStream ts(&file);
            qApp->setStyleSheet(ts.readAll());
        }
    } else if (themeName == "qdss_light") {
        QFile file(":/qdarkstyle/light/lightstyle.qss");
        if (file.open(QFile::ReadOnly | QFile::Text)) {
            QTextStream ts(&file);
            qApp->setStyleSheet(ts.readAll());
        }
    } else {
        qApp->setStyleSheet("");
    }
}


void MainWindow::on_Set_UI_Font_setButton_clicked()
{
    QFont font = ui->Set_UI_Font_nameBox->currentFont();
    font.setPointSize(ui->Set_UI_Font_sizeBox->value());
    QApplication::setFont(font, "QWidget");

    settings->beginGroup("UI");
    settings->setValue("Font_Name", ui->Set_UI_Font_nameBox->currentFont().family());
    settings->setValue("Font_Size", ui->Set_UI_Font_sizeBox->value());
    settings->endGroup();
}


void MainWindow::on_Set_UI_DataFont_setButton_clicked()
{
    QFont font = ui->Set_UI_DataFont_nameBox->currentFont();
    font.setPointSize(ui->Set_UI_DataFont_sizeBox->value());
    ui->MF_dataWidget->setFont(font);
    ui->MF_keyWidget->setFont(font);

    settings->beginGroup("UI");
    settings->setValue("DataFont_Name", ui->Set_UI_DataFont_nameBox->currentFont().family());
    settings->setValue("DataFont_Size", ui->Set_UI_DataFont_sizeBox->value());
    settings->endGroup();
}


void MainWindow::on_Set_UI_CMDFont_setButton_clicked()
{
    QFont font = ui->Set_UI_CMDFont_nameBox->currentFont();
    font.setPointSize(ui->Set_UI_CMDFont_sizeBox->value());
    ui->Raw_outputEdit->setFont(font);

    settings->beginGroup("UI");
    settings->setValue("CMDFont_Name", ui->Set_UI_CMDFont_nameBox->currentFont().family());
    settings->setValue("CMDFont_Size", ui->Set_UI_CMDFont_sizeBox->value());
    settings->endGroup();
}

void MainWindow::setupTopToolbar()
{
    connectStatusBadge = new QLabel(ui->centralwidget);
    connectStatusBadge->setObjectName("connectStatusBadge");
    connectStatusBadge->setMinimumHeight(24);
    updateConnectionBadge(false);
    ui->horizontalLayout->insertWidget(0, connectStatusBadge);

    // Client Path Browse & Auto-Detect buttons
    int pathIdx = ui->horizontalLayout->indexOf(ui->PM3_pathBox);
    btnBrowseClient = new QPushButton(tr("📁"), ui->centralwidget);
    btnBrowseClient->setObjectName("btnBrowseClient");
    btnBrowseClient->setToolTip(tr("Browse for Proxmark3 client executable..."));
    btnBrowseClient->setMaximumWidth(32);
    btnBrowseClient->setStyleSheet("padding: 3px; font-size: 10pt;");
    connect(btnBrowseClient, &QPushButton::clicked, this, &MainWindow::onBrowseClientClicked);

    btnAutoDetectClient = new QPushButton(tr("🔍 Auto"), ui->centralwidget);
    btnAutoDetectClient->setObjectName("btnAutoDetectClient");
    btnAutoDetectClient->setToolTip(tr("Automatically scan system PATH and common directories for Proxmark3 executable"));
    btnAutoDetectClient->setStyleSheet("font-weight: bold; padding: 3px 8px; font-size: 9pt;");
    connect(btnAutoDetectClient, &QPushButton::clicked, this, &MainWindow::onAutoDetectClientClicked);

    if (pathIdx != -1) {
        ui->horizontalLayout->insertWidget(pathIdx + 1, btnBrowseClient);
        ui->horizontalLayout->insertWidget(pathIdx + 2, btnAutoDetectClient);
    }

    ui->PM3_pathBox->setMaximumWidth(210);
    ui->PM3_portBox->setMaximumWidth(130);

    quickStopTopBtn = new QPushButton(tr("🛑 STOP"), ui->centralwidget);
    quickStopTopBtn->setObjectName("quickStopTopBtn");
    quickStopTopBtn->setToolTip(tr("Abort current Proxmark3 command"));
    quickStopTopBtn->setEnabled(false);
    connect(quickStopTopBtn, &QPushButton::clicked, this, &MainWindow::on_stopButton_clicked);
    ui->horizontalLayout->addWidget(quickStopTopBtn);

    quickPullEmvBtn = new QPushButton(tr("⚡ Auto-Pull"), ui->centralwidget);
    quickPullEmvBtn->setObjectName("quickPullEmvBtn");
    quickPullEmvBtn->setToolTip(tr("Scan contactless smartcard and pull all EMV / payment data into the inspector"));
    quickPullEmvBtn->setStyleSheet("background-color: #00838f; color: #ffffff; font-weight: bold; padding: 4px 8px; border-radius: 4px; border: 1px solid #00e5ff;");
    quickPullEmvBtn->setEnabled(false);
    connect(quickPullEmvBtn, &QPushButton::clicked, [this]() {
        ui->funcTab->setCurrentWidget(emvTab);
        emvTab->onAutoPullClicked();
    });
    ui->horizontalLayout->addWidget(quickPullEmvBtn);

    quickAutoTypeCloneBtn = new QPushButton(tr("🧬 Auto Type && Clone"), ui->centralwidget);
    quickAutoTypeCloneBtn->setObjectName("quickAutoTypeCloneBtn");
    quickAutoTypeCloneBtn->setToolTip(tr("Auto-detect HF/LF card type, select matching GUI profile, and guide safe cloning to a blank/magic tag"));
    quickAutoTypeCloneBtn->setStyleSheet("background-color: #1b5e20; color: #b9f6ca; font-weight: bold; padding: 4px 8px; border-radius: 4px; border: 1px solid #00e676;");
    connect(quickAutoTypeCloneBtn, &QPushButton::clicked, this, &MainWindow::onAutoTypeCloneClicked);
    ui->horizontalLayout->addWidget(quickAutoTypeCloneBtn);

    quickAiReconBtn = new QPushButton(tr("🤖 AI Recon"), ui->centralwidget);
    quickAiReconBtn->setObjectName("quickAiReconBtn");
    quickAiReconBtn->setToolTip(tr("Launch Gemini Agent autonomous card & hardware recon (Ctrl+K to open AI Agent)"));
    quickAiReconBtn->setStyleSheet("background-color: #4a148c; color: #ffffff; font-weight: bold; padding: 4px 8px; border-radius: 4px; border: 1px solid #aa00ff;");
    connect(quickAiReconBtn, &QPushButton::clicked, this, [this]() {
        launchModuleAiAssist(
            "Run a quick autonomous reconnaissance: check `get_pm3_status`, run `hf search` and `lf search` if connected, "
            "identify any card or tag on the antenna, switch to the most relevant GUI tab, and recommend next actions.");
    });
    ui->horizontalLayout->addWidget(quickAiReconBtn);

    toggleConsoleBtn = new QPushButton(tr("▼ Console"), ui->centralwidget);
    toggleConsoleBtn->setObjectName("toggleConsoleBtn");
    toggleConsoleBtn->setToolTip(tr("Toggle bottom console drawer (Ctrl+` or F12)"));
    toggleConsoleBtn->setShortcut(QKeySequence("Ctrl+`"));
    connect(toggleConsoleBtn, &QPushButton::clicked, this, &MainWindow::toggleConsoleDrawer);
    ui->horizontalLayout->addWidget(toggleConsoleBtn);
}

void MainWindow::setupConsoleDrawer()
{
    int rawIdx = ui->funcTab->indexOf(ui->rawTab);
    if (rawIdx != -1) {
        ui->funcTab->removeTab(rawIdx);
    }

    consoleDrawer = ui->rawTab;
    consoleDrawer->setParent(ui->centralwidget);

    QHBoxLayout* headerLayout = new QHBoxLayout();
    headerLayout->setContentsMargins(6, 4, 6, 4);
    headerLayout->setSpacing(8);

    QLabel* title = new QLabel(tr("<b>📟 Proxmark3 Terminal & Console</b>"), consoleDrawer);
    title->setStyleSheet("color: #00e5ff; font-size: 10pt;");
    headerLayout->addWidget(title);

    headerLayout->addStretch(1);

    consoleFilterEdit = new QLineEdit(consoleDrawer);
    consoleFilterEdit->setPlaceholderText(tr("Search log..."));
    consoleFilterEdit->setClearButtonEnabled(true);
    consoleFilterEdit->setMaximumWidth(160);
    connect(consoleFilterEdit, &QLineEdit::textChanged, this, &MainWindow::onConsoleFilterChanged);
    headerLayout->addWidget(consoleFilterEdit);

    consoleAutoScrollBox = new QCheckBox(tr("Auto-scroll"), consoleDrawer);
    consoleAutoScrollBox->setChecked(true);
    headerLayout->addWidget(consoleAutoScrollBox);

    consoleCopyBtn = new QPushButton(tr("📋 Copy"), consoleDrawer);
    consoleCopyBtn->setToolTip(tr("Copy all output to clipboard"));
    connect(consoleCopyBtn, &QPushButton::clicked, this, &MainWindow::onConsoleCopyClicked);
    headerLayout->addWidget(consoleCopyBtn);

    consoleSaveBtn = new QPushButton(tr("💾 Save..."), consoleDrawer);
    consoleSaveBtn->setToolTip(tr("Save console log to file"));
    connect(consoleSaveBtn, &QPushButton::clicked, this, &MainWindow::onConsoleSaveClicked);
    headerLayout->addWidget(consoleSaveBtn);

    aiAskBtn = new QPushButton(tr("✨ Ask Agent"), consoleDrawer);
    aiAskBtn->setToolTip(tr("Ask Gemini Agent to analyze, run diagnostic PM3 commands, or suggest next steps"));
    aiAskBtn->setStyleSheet("background-color: #4a148c; border: 1px solid #aa00ff; color: #ffffff; font-weight: bold; border-radius: 4px; padding: 4px 10px;");
    connect(aiAskBtn, &QPushButton::clicked, this, &MainWindow::onAiAskClicked);
    headerLayout->addWidget(aiAskBtn);

    aiExplainBtn = new QPushButton(tr("🤖 Explain Log"), consoleDrawer);
    aiExplainBtn->setToolTip(tr("Ask Gemini Agent to analyze recent output, run follow-up checks, and detect vulnerabilities"));
    aiExplainBtn->setStyleSheet("background-color: #311b92; border: 1px solid #7c4dff; color: #ffffff; font-weight: bold; border-radius: 4px; padding: 4px 10px;");
    connect(aiExplainBtn, &QPushButton::clicked, this, &MainWindow::onAiExplainClicked);
    headerLayout->addWidget(aiExplainBtn);

    aiStopBtn = new QPushButton(tr("⏹ Stop Agent"), consoleDrawer);
    aiStopBtn->setToolTip(tr("Abort the currently running Gemini Agent loop"));
    aiStopBtn->setStyleSheet("background-color: #b71c1c; border: 1px solid #ff5252; color: #ffffff; font-weight: bold; border-radius: 4px; padding: 4px 10px;");
    aiStopBtn->setVisible(false);
    connect(aiStopBtn, &QPushButton::clicked, this, &MainWindow::onAiStopClicked);
    headerLayout->addWidget(aiStopBtn);

    aiResetBtn = new QPushButton(tr("🧹 Reset AI"), consoleDrawer);
    aiResetBtn->setToolTip(tr("Clear Gemini Agent conversation memory"));
    connect(aiResetBtn, &QPushButton::clicked, this, &MainWindow::onAiResetClicked);
    headerLayout->addWidget(aiResetBtn);

    ui->Raw_clearOutputButton->setText(tr("🗑️ Clear"));

    consoleCloseBtn = new QPushButton("✕", consoleDrawer);
    consoleCloseBtn->setToolTip(tr("Collapse console drawer (Ctrl+`)"));
    consoleCloseBtn->setMaximumWidth(28);
    connect(consoleCloseBtn, &QPushButton::clicked, this, &MainWindow::toggleConsoleDrawer);
    headerLayout->addWidget(consoleCloseBtn);

    QVBoxLayout* vLayout = qobject_cast<QVBoxLayout*>(ui->rawTab->layout());
    if (vLayout) {
        vLayout->insertLayout(0, headerLayout);
    }

    ui->Raw_CMDEdit->setPlaceholderText(tr("Type PM3 command, or ask Gemini Agent with 'agent <task>' / '? <question>' (e.g. agent scan card & diagnose)..."));
    ui->Raw_sendCMDButton->setText(tr("Send ↵"));

    ui->Raw_outputEdit->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->Raw_outputEdit, &QPlainTextEdit::customContextMenuRequested, this, &MainWindow::onConsoleContextMenuRequested);

    ui->verticalLayout_2->removeWidget(ui->funcTab);

    mainSplitter = new QSplitter(Qt::Vertical, ui->centralwidget);
    mainSplitter->setObjectName("mainSplitter");
    mainSplitter->setChildrenCollapsible(false);
    mainSplitter->addWidget(ui->funcTab);
    mainSplitter->addWidget(consoleDrawer);

    mainSplitter->setStretchFactor(0, 65);
    mainSplitter->setStretchFactor(1, 35);

    ui->verticalLayout_2->addWidget(mainSplitter, 1);
}

void MainWindow::setupHardwareTab()
{
    hwTab = new QWidget();
    hwTab->setObjectName("hwTab");

    QVBoxLayout* mainLayout = new QVBoxLayout(hwTab);
    mainLayout->setContentsMargins(8, 8, 8, 8);

    QScrollArea* scrollArea = new QScrollArea(hwTab);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);

    QWidget* scrollContent = new QWidget();
    QVBoxLayout* contentLayout = new QVBoxLayout(scrollContent);
    contentLayout->setSpacing(12);

    // GroupBox 1: Antenna Resonance & Coil Voltages
    hwTuneGroupBox = new QGroupBox(tr("Antenna Tuning && Peak Voltages (hw tune)"), scrollContent);
    QVBoxLayout* tuneLayout = new QVBoxLayout(hwTuneGroupBox);

    QLabel* tuneDesc = new QLabel(tr("Antenna diagnostics measures LF (125 kHz) and HF (13.56 MHz) antenna resonance and coil peak voltages.<br>"
                                     "Optimal coupling requires adequate unloaded voltage (typically &gt;20V on LF, &gt;15V on HF)."), hwTuneGroupBox);
    tuneDesc->setWordWrap(true);
    tuneLayout->addWidget(tuneDesc);

    QHBoxLayout* voltageCardsLayout = new QHBoxLayout();

    // LF Card
    QFrame* lfCard = new QFrame(hwTuneGroupBox);
    lfCard->setFrameShape(QFrame::StyledPanel);
    lfCard->setStyleSheet("background-color: #1e2028; border: 1px solid #333646; border-radius: 6px; padding: 10px;");
    QVBoxLayout* lfCardLayout = new QVBoxLayout(lfCard);
    QLabel* lfTitle = new QLabel(tr("<b>Low Frequency (LF) Antenna</b>"), lfCard);
    lfTitle->setStyleSheet("color: #00e5ff; font-size: 11pt;");
    lfVoltageLabel = new QLabel(tr("<b style='font-size: 15pt; color: #888;'>-- V</b> @ 125 kHz"), lfCard);
    lfStatusBadge = new QLabel(tr("● Status: Ready to measure"), lfCard);
    lfStatusBadge->setStyleSheet("color: #a0a0b0;");
    QLabel* lfTarget = new QLabel(tr("Nominal unloaded: 20V – 65V"), lfCard);
    lfTarget->setStyleSheet("color: #707080; font-size: 9pt;");
    lfCardLayout->addWidget(lfTitle);
    lfCardLayout->addWidget(lfVoltageLabel);
    lfCardLayout->addWidget(lfStatusBadge);
    lfCardLayout->addWidget(lfTarget);
    voltageCardsLayout->addWidget(lfCard);

    // HF Card
    QFrame* hfCard = new QFrame(hwTuneGroupBox);
    hfCard->setFrameShape(QFrame::StyledPanel);
    hfCard->setStyleSheet("background-color: #1e2028; border: 1px solid #333646; border-radius: 6px; padding: 10px;");
    QVBoxLayout* hfCardLayout = new QVBoxLayout(hfCard);
    QLabel* hfTitle = new QLabel(tr("<b>High Frequency (HF) Antenna</b>"), hfCard);
    hfTitle->setStyleSheet("color: #00e5ff; font-size: 11pt;");
    hfVoltageLabel = new QLabel(tr("<b style='font-size: 15pt; color: #888;'>-- V</b> @ 13.56 MHz"), hfCard);
    hfStatusBadge = new QLabel(tr("● Status: Ready to measure"), hfCard);
    hfStatusBadge->setStyleSheet("color: #a0a0b0;");
    QLabel* hfTarget = new QLabel(tr("Nominal unloaded: 15V – 35V"), hfCard);
    hfTarget->setStyleSheet("color: #707080; font-size: 9pt;");
    hfCardLayout->addWidget(hfTitle);
    hfCardLayout->addWidget(hfVoltageLabel);
    hfCardLayout->addWidget(hfStatusBadge);
    hfCardLayout->addWidget(hfTarget);
    voltageCardsLayout->addWidget(hfCard);

    tuneLayout->addLayout(voltageCardsLayout);

    QPushButton* runTuneBtn = new QPushButton(tr("📡 Run Antenna Tune (hw tune)"), hwTuneGroupBox);
    runTuneBtn->setStyleSheet("padding: 8px 16px; font-weight: bold; background-color: #007791; color: white; border-radius: 4px;");
    connect(runTuneBtn, &QPushButton::clicked, this, &MainWindow::onQuickTuneClicked);
    tuneLayout->addWidget(runTuneBtn);

    contentLayout->addWidget(hwTuneGroupBox);

    // GroupBox 2: Device & Firmware Information
    hwDiagGroupBox = new QGroupBox(tr("Hardware && System Diagnostics"), scrollContent);
    QVBoxLayout* diagLayout = new QVBoxLayout(hwDiagGroupBox);

    QHBoxLayout* diagButtons = new QHBoxLayout();
    QPushButton* btnVersion = new QPushButton(tr("ℹ️ Hardware Version (hw version)"), hwDiagGroupBox);
    connect(btnVersion, &QPushButton::clicked, this, &MainWindow::onQuickVersionClicked);
    diagButtons->addWidget(btnVersion);

    QPushButton* btnStatus = new QPushButton(tr("⚡ Device Status (hw status)"), hwDiagGroupBox);
    connect(btnStatus, &QPushButton::clicked, this, &MainWindow::onQuickStatusClicked);
    diagButtons->addWidget(btnStatus);

    QPushButton* btnPing = new QPushButton(tr("📶 Ping Device (hw ping)"), hwDiagGroupBox);
    connect(btnPing, &QPushButton::clicked, [this]() {
        util->execCMD("hw ping");
        showConsoleDrawer();
    });
    diagButtons->addWidget(btnPing);
    diagLayout->addLayout(diagButtons);

    contentLayout->addWidget(hwDiagGroupBox);

    // GroupBox 3: Quick RFID Identification & Testing
    hwCardGroupBox = new QGroupBox(tr("Quick RFID Card Detection && Helper Tools"), scrollContent);
    QVBoxLayout* cardLayout = new QVBoxLayout(hwCardGroupBox);

    QHBoxLayout* hfButtons = new QHBoxLayout();
    QPushButton* btnHfSearch = new QPushButton(tr("🔍 Auto-Search HF Card (hf search)"), hwCardGroupBox);
    connect(btnHfSearch, &QPushButton::clicked, [this]() {
        util->execCMD("hf search");
        showConsoleDrawer();
    });
    hfButtons->addWidget(btnHfSearch);

    QPushButton* btn14aInfo = new QPushButton(tr("📋 Read 14A UID && Info (hf 14a info)"), hwCardGroupBox);
    connect(btn14aInfo, &QPushButton::clicked, [this]() {
        util->execCMD("hf 14a info");
        showConsoleDrawer();
    });
    hfButtons->addWidget(btn14aInfo);
    cardLayout->addLayout(hfButtons);

    QHBoxLayout* lfButtons = new QHBoxLayout();
    QPushButton* btnLfSearch = new QPushButton(tr("🔍 Auto-Search LF Tag (lf search)"), hwCardGroupBox);
    connect(btnLfSearch, &QPushButton::clicked, [this]() {
        util->execCMD("lf search");
        showConsoleDrawer();
    });
    lfButtons->addWidget(btnLfSearch);

    QPushButton* btnEmRead = new QPushButton(tr("📻 Read EM410x (lf em 410x reader)"), hwCardGroupBox);
    connect(btnEmRead, &QPushButton::clicked, [this]() {
        util->execCMD("lf em 410x reader");
        showConsoleDrawer();
    });
    lfButtons->addWidget(btnEmRead);

    QPushButton* btnHidRead = new QPushButton(tr("🏢 Read HID Prox (lf hid read)"), hwCardGroupBox);
    connect(btnHidRead, &QPushButton::clicked, [this]() {
        util->execCMD("lf hid read");
        showConsoleDrawer();
    });
    lfButtons->addWidget(btnHidRead);
    cardLayout->addLayout(lfButtons);

    QPushButton* btnHwAutoClone = new QPushButton(tr("🧬 Auto-Detect Card Type && Clone Wizard"), hwCardGroupBox);
    btnHwAutoClone->setStyleSheet("background-color: #1b5e20; border: 1px solid #00e676; color: #b9f6ca; font-weight: bold; padding: 6px 12px;");
    connect(btnHwAutoClone, &QPushButton::clicked, this, &MainWindow::onAutoTypeCloneClicked);
    cardLayout->addWidget(btnHwAutoClone);

    contentLayout->addWidget(hwCardGroupBox);

    // GroupBox 4: AI Hardware & RF Diagnostics
    QGroupBox* hwAiGroupBox = new QGroupBox(tr("🤖 AI Hardware && RF Diagnostics"), scrollContent);
    QHBoxLayout* hwAiLayout = new QHBoxLayout(hwAiGroupBox);
    hwAiLayout->setSpacing(8);

    QPushButton* btnAiHwHealth = new QPushButton(tr("🩺 AI Full Hardware Health Check"), hwAiGroupBox);
    btnAiHwHealth->setStyleSheet("background-color: #4a148c; border: 1px solid #aa00ff; color: #ffffff; font-weight: bold; padding: 6px 12px;");
    connect(btnAiHwHealth, &QPushButton::clicked, this, [this]() {
        launchModuleAiAssist(
            "Run a comprehensive Proxmark3 hardware diagnostic: check `get_pm3_status`, run `hw status`, `hw version`, and `hw tune`, "
            "and check `get_lf_config_state`. Evaluate LF/HF peak coil voltages, firmware match, and flag any detuning or connection issues.");
    });
    hwAiLayout->addWidget(btnAiHwHealth);

    QPushButton* btnAiSmartDetect = new QPushButton(tr("⚡ AI Smart Auto-Identify Card"), hwAiGroupBox);
    btnAiSmartDetect->setStyleSheet("background-color: #311b92; border: 1px solid #7c4dff; color: #ffffff; font-weight: bold; padding: 6px 12px;");
    connect(btnAiSmartDetect, &QPushButton::clicked, this, [this]() {
        launchModuleAiAssist(
            "Automatically identify whatever card or tag is on the Proxmark3 antenna: run `hf search` and `lf search`, "
            "report the protocol/UID/ATQA/SAK or LF modulation, switch the GUI to the best matching module tab using `switch_gui_tab`, and recommend next commands.");
    });
    hwAiLayout->addWidget(btnAiSmartDetect);
    hwAiLayout->addStretch(1);

    contentLayout->addWidget(hwAiGroupBox);

    contentLayout->addStretch(1);
    scrollArea->setWidget(scrollContent);
    mainLayout->addWidget(scrollArea);

    int settingsIdx = ui->funcTab->indexOf(ui->settingsTab);
    ui->funcTab->insertTab(settingsIdx >= 0 ? settingsIdx : ui->funcTab->count(), hwTab, tr("Hardware && Diagnostics"));
}

void MainWindow::setupModuleAIBars()
{
    // 1. Mifare Tab AI Copilot Bar
    if (ui->mifareTab && ui->verticalLayout_7) {
        QFrame* mfAiBar = new QFrame(ui->mifareTab);
        mfAiBar->setStyleSheet("QFrame { background-color: #191728; border: 1px solid #5e35b1; border-radius: 6px; }");
        QHBoxLayout* h = new QHBoxLayout(mfAiBar);
        h->setContentsMargins(10, 5, 10, 5);
        h->setSpacing(8);

        QLabel* lbl = new QLabel(tr("<b>🤖 AI Mifare Copilot:</b>"), mfAiBar);
        lbl->setStyleSheet("color: #e040fb; border: none;");
        h->addWidget(lbl);

        QPushButton* btnMfAudit = new QPushButton(tr("⚡ AI Auto-Audit Card"), mfAiBar);
        btnMfAudit->setStyleSheet("background-color: #4a148c; border: 1px solid #aa00ff; color: #ffffff; font-weight: bold; padding: 4px 10px;");
        connect(btnMfAudit, &QPushButton::clicked, this, [this]() {
            launchModuleAiAssist(
                "Perform a Mifare Classic audit: inspect the Mifare tab with `get_mifare_state`, run `hf mf info` and `hf 14a info` if Proxmark3 is connected, "
                "determine card size/UID/PRNG/magic status, and propose the fastest safe key recovery workflow.");
        });
        h->addWidget(btnMfAudit);

        QPushButton* btnMfKeys = new QPushButton(tr("🗝️ AI Analyze Keys && Access Bits"), mfAiBar);
        btnMfKeys->setStyleSheet("background-color: #311b92; border: 1px solid #7c4dff; color: #ffffff; font-weight: bold; padding: 4px 10px;");
        connect(btnMfKeys, &QPushButton::clicked, this, [this]() {
            launchModuleAiAssist(
                "Inspect all keys and sector trailers in the Mifare tab using `get_mifare_state(include_blocks=true)`. "
                "Identify weak/default keys (e.g. FFFFFFFFFFFF, A0A1A2A3A4A5, D3F7D3F7D3F7), decode access bits if trailer blocks are present, and suggest hardening or recovery steps.");
        });
        h->addWidget(btnMfKeys);

        QPushButton* btnMfDump = new QPushButton(tr("🔍 AI Decode Loaded Dump"), mfAiBar);
        connect(btnMfDump, &QPushButton::clicked, this, [this]() {
            launchModuleAiAssist(
                "Inspect the loaded Mifare dump data using `get_mifare_state(include_blocks=true)`. "
                "Decode Block 0 manufacturer/UID/BCC, check for MAD/NDEF/value blocks or readable ASCII strings, and summarize what data is stored in each populated sector.");
        });
        h->addWidget(btnMfDump);

        h->addStretch(1);
        ui->verticalLayout_7->insertWidget(0, mfAiBar);
    }

    // 2. LF Tab AI Copilot Bar
    if (ui->lfTab && ui->verticalLayout_14) {
        QFrame* lfAiBar = new QFrame(ui->lfTab);
        lfAiBar->setStyleSheet("QFrame { background-color: #191728; border: 1px solid #5e35b1; border-radius: 6px; }");
        QHBoxLayout* h = new QHBoxLayout(lfAiBar);
        h->setContentsMargins(10, 5, 10, 5);
        h->setSpacing(8);

        QLabel* lbl = new QLabel(tr("<b>🤖 AI LF Copilot:</b>"), lfAiBar);
        lbl->setStyleSheet("color: #e040fb; border: none;");
        h->addWidget(lbl);

        QPushButton* btnLfIdentify = new QPushButton(tr("🔍 AI Identify LF Tag"), lfAiBar);
        btnLfIdentify->setStyleSheet("background-color: #4a148c; border: 1px solid #aa00ff; color: #ffffff; font-weight: bold; padding: 4px 10px;");
        connect(btnLfIdentify, &QPushButton::clicked, this, [this]() {
            launchModuleAiAssist(
                "Identify the Low Frequency tag on the LF coil: check `get_lf_config_state`, run `lf search` (and `lf t55xx detect` if applicable), "
                "report tag protocol (EM410x, HID Prox, Indala, AWID, FDX-B, etc.), raw ID, and exact cloning or demodulation steps.");
        });
        h->addWidget(btnLfIdentify);

        QPushButton* btnLfTune = new QPushButton(tr("📡 AI Optimize LF Config && Tuning"), lfAiBar);
        btnLfTune->setStyleSheet("background-color: #311b92; border: 1px solid #7c4dff; color: #ffffff; font-weight: bold; padding: 4px 10px;");
        connect(btnLfTune, &QPushButton::clicked, this, [this]() {
            launchModuleAiAssist(
                "Inspect current LF sampling settings via `get_lf_config_state` and run `hw tune` if connected. "
                "Evaluate 125 kHz vs 134.2 kHz resonance voltage, divisor, decimation, and trigger threshold, and recommend optimal LF configuration.");
        });
        h->addWidget(btnLfTune);

        h->addStretch(1);
        ui->verticalLayout_14->insertWidget(0, lfAiBar);
    }
}

void MainWindow::launchModuleAiAssist(const QString &prompt)
{
    if (prompt.trimmed().isEmpty()) return;
    if (agentTab) {
        ui->funcTab->setCurrentWidget(agentTab);
    }
    onAgentTabPromptRequested(prompt, true);
}

void MainWindow::onConsoleContextMenuRequested(const QPoint &pos)
{
    QMenu *menu = ui->Raw_outputEdit->createStandardContextMenu();
    if (!menu) return;

    menu->addSeparator();

    QString selected = ui->Raw_outputEdit->textCursor().selectedText();
    selected.replace(QChar(0x2029), '\n');
    selected = selected.trimmed();

    if (!selected.isEmpty()) {
        QAction *askSelAct = menu->addAction(tr("🤖 Ask Gemini About Selected Text"));
        connect(askSelAct, &QAction::triggered, this, [this, selected]() {
            QString snippet = selected.left(2000);
            launchModuleAiAssist(QString(
                "Explain this selected Proxmark3 console snippet, decode any UIDs/ATQA/SAK/TLV/hex values or errors, "
                "and recommend the best next commands:\n```\n%1\n```").arg(snippet));
        });
    }

    QAction *explainAct = menu->addAction(tr("🤖 Explain Recent Console Log"));
    connect(explainAct, &QAction::triggered, this, &MainWindow::onAiExplainClicked);

    menu->exec(ui->Raw_outputEdit->mapToGlobal(pos));
    menu->deleteLater();
}

void MainWindow::updateConnectionBadge(bool connected, const QString& info)
{
    if (connectStatusBadge == nullptr) return;
    if (connected) {
        QString port = ui->PM3_portBox->currentText();
        QString desc = info.isEmpty() ? port : info;
        connectStatusBadge->setText(tr("● Connected: %1").arg(desc));
        connectStatusBadge->setStyleSheet("background-color: #1b5e20; color: #b9f6ca; border: 1px solid #00e676; border-radius: 4px; padding: 4px 10px; font-weight: bold; font-size: 10pt;");
    } else {
        connectStatusBadge->setText(tr("● Disconnected"));
        connectStatusBadge->setStyleSheet("background-color: #3e2723; color: #ff8a80; border: 1px solid #d32f2f; border-radius: 4px; padding: 4px 10px; font-weight: bold; font-size: 10pt;");
    }
}

void MainWindow::showConsoleDrawer()
{
    if (consoleDrawer != nullptr && !consoleDrawerVisible) {
        consoleDrawerVisible = true;
        consoleDrawer->setVisible(true);
        if (toggleConsoleBtn) toggleConsoleBtn->setText(tr("▼ Console"));
        if (mainSplitter) {
            mainSplitter->setSizes({height() * 65 / 100, height() * 35 / 100});
        }
    }
}

void MainWindow::toggleConsoleDrawer()
{
    if (consoleDrawer == nullptr) return;
    consoleDrawerVisible = !consoleDrawerVisible;
    consoleDrawer->setVisible(consoleDrawerVisible);
    if (toggleConsoleBtn) {
        toggleConsoleBtn->setText(consoleDrawerVisible ? tr("▼ Console") : tr("▲ Console"));
    }
    if (consoleDrawerVisible && mainSplitter) {
        QList<int> sizes = mainSplitter->sizes();
        if (sizes.size() >= 2 && sizes[1] < 80) {
            mainSplitter->setSizes({height() * 65 / 100, height() * 35 / 100});
        }
    }
}

void MainWindow::onConsoleCopyClicked()
{
    QClipboard *clipboard = QApplication::clipboard();
    clipboard->setText(ui->Raw_outputEdit->toPlainText());
    setStatusBar(programStatusBar, tr("Console log copied to clipboard"));
}

void MainWindow::onConsoleSaveClicked()
{
    QString fileName = QFileDialog::getSaveFileName(this, tr("Save Console Log"),
                                                    QDir::currentPath() + "/pm3_log.txt",
                                                    tr("Text Files (*.txt);;Log Files (*.log);;All Files (*)"));
    if (!fileName.isEmpty()) {
        QFile file(fileName);
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream out(&file);
            out << ui->Raw_outputEdit->toPlainText();
            file.close();
            setStatusBar(programStatusBar, tr("Console log saved"));
        } else {
            QMessageBox::warning(this, tr("Error"), tr("Failed to save file: ") + file.errorString());
        }
    }
}

void MainWindow::onConsoleFilterChanged(const QString& text)
{
    if (text.isEmpty()) {
        return;
    }
    ui->Raw_outputEdit->find(text);
}

void MainWindow::onQuickTuneClicked()
{
    util->execCMD("hw tune");
    showConsoleDrawer();
}

void MainWindow::onQuickVersionClicked()
{
    util->execCMD("hw version");
    showConsoleDrawer();
}

void MainWindow::onQuickStatusClicked()
{
    util->execCMD("hw status");
    showConsoleDrawer();
}

void MainWindow::onAutoTypeCloneClicked()
{
    showConsoleDrawer();

    if (!pm3state) {
        QMessageBox msg(this);
        msg.setWindowTitle(tr("Auto Type & Clone"));
        msg.setIcon(QMessageBox::Information);
        msg.setText(tr("Proxmark3 is not connected."));
        msg.setInformativeText(tr("Connect your Proxmark3 device to automatically detect a card's type and clone it, or ask Gemini Agent to plan a cloning workflow."));
        QPushButton *btnAskAi = msg.addButton(tr("🤖 Ask Gemini Agent"), QMessageBox::ActionRole);
        msg.addButton(QMessageBox::Ok);
        msg.exec();
        if (msg.clickedButton() == btnAskAi) {
            launchModuleAiAssist("Help me plan an RFID/NFC card identification and cloning workflow (Mifare Classic, Ultralight/NTAG, EM410x, HID Prox, or T5577).");
        }
        return;
    }

    setStatusBar(programStatusBar, tr("Auto-detecting HF/LF card type..."));
    refreshOutput("\n[+] 🧬 Auto Type & Clone: Scanning HF (13.56 MHz) antenna...\n");
    QString rawHf = util->execCMDWithOutput("hf search", Util::ReturnTrigger(3500));

    static QRegularExpression ansiRegex("\x1B\\[[0-9;]*[a-zA-Z]");
    QString hfOut = rawHf;
    hfOut.remove(ansiRegex);

    bool foundHf = hfOut.contains("UID:", Qt::CaseInsensitive) ||
                   hfOut.contains("Valid ISO 14443", Qt::CaseInsensitive) ||
                   hfOut.contains("Valid ISO 15693", Qt::CaseInsensitive) ||
                   hfOut.contains("MIFARE", Qt::CaseInsensitive) ||
                   hfOut.contains("NTAG", Qt::CaseInsensitive) ||
                   hfOut.contains("iCLASS", Qt::CaseInsensitive);

    QString lfOut;
    bool foundLf = false;
    if (!foundHf) {
        refreshOutput("[+] 🧬 Auto Type & Clone: No HF tag found. Scanning LF (125 kHz) antenna...\n");
        QString rawLf = util->execCMDWithOutput("lf search", Util::ReturnTrigger(4500));
        lfOut = rawLf;
        lfOut.remove(ansiRegex);
        foundLf = lfOut.contains("Valid ", Qt::CaseInsensitive) ||
                  lfOut.contains("EM410x", Qt::CaseInsensitive) ||
                  lfOut.contains("HID", Qt::CaseInsensitive) ||
                  lfOut.contains("Indala", Qt::CaseInsensitive) ||
                  lfOut.contains("AWID", Qt::CaseInsensitive) ||
                  lfOut.contains("IO Prox", Qt::CaseInsensitive) ||
                  lfOut.contains("Viking", Qt::CaseInsensitive) ||
                  lfOut.contains("T55x", Qt::CaseInsensitive);
    }

    QString detectedFreq;
    QString detectedType;
    QString detectedId;
    QString detectedAtqa;
    QString detectedSak;
    QString targetHint;
    QString fullScanOutput = foundHf ? hfOut : lfOut;

    struct CloneOption {
        QString label;
        QString command;
        bool swapBeforeRun;
        bool isFullMifareAutopwnClone;
    };
    QList<CloneOption> options;

    if (foundHf) {
        detectedFreq = "HF (13.56 MHz)";
        QRegularExpression uidRe("UID\\s*:\\s*([0-9A-Fa-f\\s]{8,30})");
        QRegularExpression atqaRe("ATQA\\s*:\\s*([0-9A-Fa-f\\s]{4,6})");
        QRegularExpression sakRe("SAK\\s*:\\s*([0-9A-Fa-f]{2})");

        QRegularExpressionMatch uidM = uidRe.match(hfOut);
        if (uidM.hasMatch()) {
            detectedId = uidM.captured(1).remove(QRegularExpression("\\s+")).toUpper();
        }
        QRegularExpressionMatch atqaM = atqaRe.match(hfOut);
        if (atqaM.hasMatch()) {
            detectedAtqa = atqaM.captured(1).remove(QRegularExpression("\\s+")).toUpper();
        }
        QRegularExpressionMatch sakM = sakRe.match(hfOut);
        if (sakM.hasMatch()) {
            detectedSak = sakM.captured(1).toUpper();
        }

        // Auto-select Mifare card type & switch GUI tab
        int mfTypeId = -1;
        if (hfOut.contains("MIFARE Mini", Qt::CaseInsensitive) || detectedSak == "09") {
            detectedType = "MIFARE Classic Mini (320B)";
            mfTypeId = 0;
        } else if (hfOut.contains("MIFARE Classic 4K", Qt::CaseInsensitive) || detectedSak == "18") {
            detectedType = "MIFARE Classic 4K";
            mfTypeId = 4;
        } else if (hfOut.contains("MIFARE Classic 2K", Qt::CaseInsensitive)) {
            detectedType = "MIFARE Classic 2K";
            mfTypeId = 2;
        } else if (hfOut.contains("MIFARE Classic", Qt::CaseInsensitive) || detectedSak == "08") {
            detectedType = "MIFARE Classic 1K";
            mfTypeId = 1;
        } else if (hfOut.contains("NTAG", Qt::CaseInsensitive) || hfOut.contains("Ultralight", Qt::CaseInsensitive) || detectedSak == "00") {
            detectedType = "MIFARE Ultralight / NTAG";
        } else if (detectedSak == "20" || hfOut.contains("EMV", Qt::CaseInsensitive) || hfOut.contains("ISO 14443-4", Qt::CaseInsensitive)) {
            detectedType = "ISO 14443-4 / EMV Smartcard";
        } else {
            detectedType = "HF ISO 14443-A / Generic HF Tag";
        }

        if (mfTypeId != -1) {
            if (MFCardTypeBtnGroup && MFCardTypeBtnGroup->button(mfTypeId)) {
                MFCardTypeBtnGroup->blockSignals(true);
                MFCardTypeBtnGroup->button(mfTypeId)->setChecked(true);
                MFCardTypeBtnGroup->blockSignals(false);
            }
            mifare->setCardType(mfTypeId);
            MF_widgetReset();
            ui->funcTab->setCurrentWidget(ui->mifareTab);
            targetHint = tr("Chinese Magic Card (Gen1a / Gen2)");

            QString sizeFlag = (mfTypeId == 0) ? "--mini" : (mfTypeId == 2) ? "--2k" : (mfTypeId == 4) ? "--4k" : "--1k";
            options.append({
                tr("Full Clone: Auto-Pwn source + Cload dump to Magic Gen1a"),
                QString("hf mf autopwn %1").arg(sizeFlag),
                false,
                true
            });
            if (!detectedId.isEmpty()) {
                QString csetCmd = QString("hf mf csetuid -u %1").arg(detectedId);
                if (!detectedAtqa.isEmpty()) csetCmd += QString(" -a %1").arg(detectedAtqa);
                if (!detectedSak.isEmpty()) csetCmd += QString(" -s %1").arg(detectedSak);
                options.append({
                    tr("UID-Only Clone to Magic Gen1a (csetuid)"),
                    csetCmd,
                    true,
                    false
                });
            }
            options.append({
                tr("Auto-Pwn & Dump Source Only (no write)"),
                QString("hf mf autopwn %1").arg(sizeFlag),
                false,
                false
            });
        } else if (detectedType.contains("Ultralight")) {
            targetHint = tr("Magic Ultralight / NTAG21x");
            options.append({tr("Dump Source Ultralight / NTAG Memory"), "hf mfu dump", false, false});
            if (!detectedId.isEmpty()) {
                options.append({tr("Set UID on Magic Ultralight (csetuid)"), QString("hf mfu csetuid -u %1").arg(detectedId), true, false});
            }
        } else if (detectedType.contains("EMV")) {
            ui->funcTab->setCurrentWidget(emvTab);
            targetHint = tr("EMV Smartcard (Cryptographic — inspect/simulate instead of raw UID clone)");
            options.append({tr("Inspect EMV Card (hf emv scan -at)"), "hf emv scan -at", false, false});
            if (!detectedId.isEmpty()) {
                options.append({tr("Simulate ISO14443-A UID (hf 14a sim)"), QString("hf 14a sim -t 1 -u %1").arg(detectedId), false, false});
            }
        } else if (!detectedId.isEmpty()) {
            targetHint = tr("Compatible Magic 14A Card");
            options.append({tr("Simulate UID (hf 14a sim)"), QString("hf 14a sim -t 1 -u %1").arg(detectedId), false, false});
        }
    } else if (foundLf) {
        detectedFreq = "LF (125 kHz)";
        targetHint = tr("Blank Writable T5577 / Q5 (T5555)");

        if (lfOut.contains("EM410x", Qt::CaseInsensitive)) {
            detectedType = "EM410x (125 kHz)";
            QRegularExpression emRe("(?:ID|EM 410x ID)\\s*[:=]?\\s*([0-9A-Fa-f]{10})", QRegularExpression::CaseInsensitiveOption);
            QRegularExpressionMatch m = emRe.match(lfOut);
            detectedId = m.hasMatch() ? m.captured(1).toUpper() : QString();
            if (!detectedId.isEmpty() && t55xxTab) {
                t55xxTab->setEm410xId(detectedId);
                t55xxTab->setTargetChip("t55x7");
                ui->funcTab->setCurrentWidget(t55xxTab);
                options.append({tr("Clone EM410x to T5577"), QString("lf em 410x clone --id %1").arg(detectedId), true, false});
                options.append({tr("Clone EM410x to Q5 / T5555"), QString("lf em 410x clone --id %1 --q5").arg(detectedId), true, false});
            }
        } else if (lfOut.contains("HID", Qt::CaseInsensitive)) {
            detectedType = "HID Prox (125 kHz)";
            QRegularExpression rawRe("raw\\s*[:=]?\\s*([0-9A-Fa-f]{8,24})", QRegularExpression::CaseInsensitiveOption);
            QRegularExpressionMatch m = rawRe.match(lfOut);
            detectedId = m.hasMatch() ? m.captured(1).toUpper() : QString();
            ui->funcTab->setCurrentWidget(t55xxTab);
            if (!detectedId.isEmpty()) {
                options.append({tr("Clone HID Prox to T5577"), QString("lf hid clone -r %1").arg(detectedId), true, false});
                options.append({tr("Clone HID Prox to Q5 / T5555"), QString("lf hid clone -r %1 --q5").arg(detectedId), true, false});
            }
        } else if (lfOut.contains("Indala", Qt::CaseInsensitive)) {
            detectedType = "Indala (125 kHz)";
            QRegularExpression rawRe("raw\\s*[:=]?\\s*([0-9A-Fa-f]{16,56})", QRegularExpression::CaseInsensitiveOption);
            QRegularExpressionMatch m = rawRe.match(lfOut);
            detectedId = m.hasMatch() ? m.captured(1).toUpper() : QString();
            if (!detectedId.isEmpty()) {
                options.append({tr("Clone Indala to T5577"), QString("lf indala clone -r %1").arg(detectedId), true, false});
            }
        } else if (lfOut.contains("Viking", Qt::CaseInsensitive)) {
            detectedType = "Viking (125 kHz)";
            QRegularExpression idRe("ID\\s*[:=]?\\s*([0-9A-Fa-f]{8})", QRegularExpression::CaseInsensitiveOption);
            QRegularExpressionMatch m = idRe.match(lfOut);
            detectedId = m.hasMatch() ? m.captured(1).toUpper() : QString();
            if (!detectedId.isEmpty()) {
                options.append({tr("Clone Viking to T5577"), QString("lf viking clone --id %1").arg(detectedId), true, false});
            }
        } else if (lfOut.contains("T55x", Qt::CaseInsensitive)) {
            detectedType = "T55xx Writable Tag (Blank / Configured)";
            ui->funcTab->setCurrentWidget(t55xxTab);
            options.append({tr("Inspect T55xx Info (lf t55xx info)"), "lf t55xx info", false, false});
        } else {
            detectedType = "LF 125 kHz Tag";
        }
    }

    setStatusBar(programStatusBar, tr("Auto-detect complete"));

    if (!foundHf && !foundLf) {
        QMessageBox msg(this);
        msg.setWindowTitle(tr("Auto Type & Clone — No Tag Detected"));
        msg.setIcon(QMessageBox::Warning);
        msg.setText(tr("No HF (13.56 MHz) or LF (125 kHz) tag was detected on the Proxmark3 antenna."));
        msg.setInformativeText(tr("Make sure the card is centered on the correct coil and try again, or ask Gemini Agent to run antenna tuning diagnostics."));
        QPushButton *btnAi = msg.addButton(tr("🤖 Diagnose with Gemini"), QMessageBox::ActionRole);
        msg.addButton(QMessageBox::Ok);
        msg.exec();
        if (msg.clickedButton() == btnAi) {
            launchModuleAiAssist("Auto Type & Clone found no tag on HF or LF. Run `hw tune` and `hw status` to check antenna health and help troubleshoot.");
        }
        return;
    }

    // Phase 2: Interactive Auto Type & Clone Wizard Dialog
    QDialog dlg(this);
    dlg.setWindowTitle(tr("🧬 Auto Type & Clone"));
    dlg.setMinimumWidth(540);
    QVBoxLayout *v = new QVBoxLayout(&dlg);
    v->setSpacing(10);

    QString summaryHtml = QString(
        "<div style='background:#14151c; border:1px solid #00e676; border-radius:6px; padding:10px;'>"
        "<div style='color:#00e676; font-weight:bold; font-size:11pt; margin-bottom:4px;'>✓ Detected: %1</div>"
        "<div style='color:#cfd8dc;'><b>Frequency:</b> %2</div>"
        "%3%4%5"
        "<div style='color:#80d8ff; margin-top:4px;'><b>Recommended Target:</b> %6</div>"
        "</div>"
    ).arg(
        detectedType.toHtmlEscaped(),
        detectedFreq.toHtmlEscaped(),
        detectedId.isEmpty() ? "" : QString("<div style='color:#ffffff;'><b>UID / Tag ID:</b> <code>%1</code></div>").arg(detectedId.toHtmlEscaped()),
        detectedAtqa.isEmpty() ? "" : QString("<div style='color:#cfd8dc;'><b>ATQA / SAK:</b> <code>%1</code> / <code>%2</code></div>").arg(detectedAtqa.toHtmlEscaped(), detectedSak.toHtmlEscaped()),
        "",
        targetHint.isEmpty() ? tr("Compatible writable tag") : targetHint.toHtmlEscaped()
    );

    QLabel *lblSummary = new QLabel(summaryHtml, &dlg);
    lblSummary->setTextFormat(Qt::RichText);
    lblSummary->setWordWrap(true);
    v->addWidget(lblSummary);

    QLabel *lblMode = new QLabel(tr("<b>Clone / Action Workflow:</b>"), &dlg);
    v->addWidget(lblMode);

    QComboBox *comboMode = new QComboBox(&dlg);
    for (const CloneOption &opt : options) {
        comboMode->addItem(opt.label);
    }
    if (options.isEmpty()) {
        comboMode->addItem(tr("Manual / Custom Clone Command"));
    }
    v->addWidget(comboMode);

    QLabel *lblCmd = new QLabel(tr("<b>Command to Execute:</b>"), &dlg);
    v->addWidget(lblCmd);

    QLineEdit *editCmd = new QLineEdit(&dlg);
    editCmd->setStyleSheet("font-family: 'DejaVu Sans Mono', 'Consolas', monospace; color: #64ffda;");
    if (!options.isEmpty()) {
        editCmd->setText(options.first().command);
    }
    connect(comboMode, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, [&](int idx) {
        if (idx >= 0 && idx < options.size()) {
            editCmd->setText(options[idx].command);
        }
    });
    v->addWidget(editCmd);

    QHBoxLayout *btnRow = new QHBoxLayout();
    QPushButton *btnRun = new QPushButton(tr("🧬 Execute Auto-Clone"), &dlg);
    btnRun->setStyleSheet("background-color: #1b5e20; border: 1px solid #00e676; color: #ffffff; font-weight: bold; padding: 6px 14px;");
    QPushButton *btnAi = new QPushButton(tr("🤖 Hand Off to Gemini Agent"), &dlg);
    btnAi->setStyleSheet("background-color: #4a148c; border: 1px solid #aa00ff; color: #ffffff; font-weight: bold; padding: 6px 12px;");
    QPushButton *btnCancel = new QPushButton(tr("Cancel"), &dlg);
    btnRow->addWidget(btnRun);
    btnRow->addWidget(btnAi);
    btnRow->addStretch(1);
    btnRow->addWidget(btnCancel);
    v->addLayout(btnRow);

    int dlgResult = 0; // 1 = run, 2 = hand off to AI
    connect(btnRun, &QPushButton::clicked, &dlg, [&]() { dlgResult = 1; dlg.accept(); });
    connect(btnAi, &QPushButton::clicked, &dlg, [&]() { dlgResult = 2; dlg.accept(); });
    connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    if (dlgResult == 2) {
        launchModuleAiAssist(QString(
            "Auto Type & Clone detected a **%1** (%2, ID/UID: `%3`). Help me complete the safest cloning workflow based on this scan output:\n```\n%4\n```")
            .arg(detectedType, detectedFreq, detectedId.isEmpty() ? "unknown" : detectedId, fullScanOutput.right(1500)));
        return;
    }

    QString cmdToRun = editCmd->text().trimmed();
    if (cmdToRun.isEmpty()) {
        return;
    }

    int idx = comboMode->currentIndex();
    bool needsSwap = (idx >= 0 && idx < options.size()) ? options[idx].swapBeforeRun : true;
    bool fullMfClone = (idx >= 0 && idx < options.size()) ? options[idx].isFullMifareAutopwnClone : false;

    if (fullMfClone) {
        refreshOutput(QString("\n[+] 🧬 Step 1/2: Running source dump: %1\n").arg(cmdToRun));
        refreshCMD(cmdToRun);
        QString pwnOut = util->execCMDWithOutput(cmdToRun, Util::ReturnTrigger(15000));
        pwnOut.remove(ansiRegex);

        // Locate generated dump .bin file in working directory
        QString dumpFile;
        QRegularExpression dumpRe("(hf-mf-[0-9A-Fa-f]+-dump[^\\s\"']*\\.bin)");
        QRegularExpressionMatch dm = dumpRe.match(pwnOut);
        if (dm.hasMatch()) {
            dumpFile = dm.captured(1);
        } else {
            QDir dir = (clientWorkingDir && clientWorkingDir->exists() && !clientWorkingDir->path().isEmpty())
                ? *clientWorkingDir
                : QDir::current();
            QFileInfoList bins = dir.entryInfoList(QStringList() << "hf-mf-*-dump*.bin", QDir::Files, QDir::Time);
            if (!bins.isEmpty()) {
                dumpFile = bins.first().fileName();
            }
        }

        if (dumpFile.isEmpty()) {
            QMessageBox::warning(this, tr("Auto Type & Clone"),
                tr("Auto-pwn finished, but no dump .bin file was detected in the working directory.\nCheck the console log for details."));
            return;
        }

        // Load dump into Mifare table too
        QDir dir = (clientWorkingDir && clientWorkingDir->exists() && !clientWorkingDir->path().isEmpty())
            ? *clientWorkingDir
            : QDir::current();
        if (QFile::exists(dir.filePath(dumpFile))) {
            mifare->data_loadDataFile(dir.filePath(dumpFile));
            mifare->data_syncWithDataWidget(true);
        }

        QMessageBox::StandardButton ready = QMessageBox::question(
            this,
            tr("Swap to Blank Magic Card (Step 2/2)"),
            tr("Source dump saved to:\n%1\n\nRemove the original card and place your blank Magic Gen1a card on the HF antenna.\n\nWrite clone now using `hf mf cload -f %1`?").arg(dumpFile),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::Yes);

        if (ready == QMessageBox::Yes) {
            QString cloadCmd = QString("hf mf cload -f %1").arg(dumpFile);
            refreshOutput(QString("\n[+] 🧬 Step 2/2: Writing clone to Magic Gen1a: %1\n").arg(cloadCmd));
            refreshCMD(cloadCmd);
            util->execCMD(cloadCmd);
        }
        return;
    }

    if (needsSwap) {
        QMessageBox::StandardButton ready = QMessageBox::question(
            this,
            tr("Place Blank / Magic Target Tag"),
            tr("Remove the source card and place your writable target tag (%1) on the Proxmark3 antenna.\n\nReady to execute:\n%2")
                .arg(targetHint.isEmpty() ? tr("blank/magic tag") : targetHint, cmdToRun),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::Yes);
        if (ready != QMessageBox::Yes) {
            refreshOutput("[!] 🧬 Auto Type & Clone cancelled before write.\n");
            return;
        }
    }

    refreshOutput(QString("\n[+] 🧬 Executing: %1\n").arg(cmdToRun));
    refreshCMD(cmdToRun);
    util->execCMD(cmdToRun);
}

QString MainWindow::getModernDarkStyle()
{
    return QString(
        "QMainWindow, QWidget {"
        "    background-color: #16171d;"
        "    color: #e4e4ec;"
        "    font-family: 'Segoe UI', 'Ubuntu', 'DejaVu Sans', sans-serif;"
        "}"
        "QTabWidget::pane {"
        "    border: 1px solid #282a36;"
        "    background-color: #1b1c24;"
        "    border-radius: 4px;"
        "}"
        "QTabBar::tab {"
        "    background: #14151b;"
        "    color: #8c8ea0;"
        "    padding: 7px 18px;"
        "    margin-right: 2px;"
        "    border-top-left-radius: 4px;"
        "    border-top-right-radius: 4px;"
        "    font-weight: 600;"
        "    font-size: 10pt;"
        "}"
        "QTabBar::tab:selected {"
        "    background: #1b1c24;"
        "    color: #00e5ff;"
        "    border-bottom: 2px solid #00e5ff;"
        "}"
        "QTabBar::tab:hover:!selected {"
        "    background: #20222e;"
        "    color: #ffffff;"
        "}"
        "QGroupBox {"
        "    border: 1px solid #2d2f3d;"
        "    border-radius: 6px;"
        "    margin-top: 14px;"
        "    padding: 12px 6px 6px 6px;"
        "    font-weight: bold;"
        "    background-color: #1a1b23;"
        "}"
        "QGroupBox::title {"
        "    subcontrol-origin: margin;"
        "    subcontrol-position: top left;"
        "    left: 10px;"
        "    padding: 0 5px;"
        "    color: #00e5ff;"
        "}"
        "QPushButton {"
        "    background-color: #262834;"
        "    border: 1px solid #36394c;"
        "    border-radius: 4px;"
        "    padding: 5px 12px;"
        "    color: #e4e4ec;"
        "    font-weight: 500;"
        "    min-height: 22px;"
        "}"
        "QPushButton:hover {"
        "    background-color: #313444;"
        "    border-color: #00b4d8;"
        "    color: #ffffff;"
        "}"
        "QPushButton:pressed {"
        "    background-color: #1c1d26;"
        "    border-color: #007791;"
        "}"
        "QPushButton:disabled {"
        "    background-color: #191a22;"
        "    border-color: #252632;"
        "    color: #555666;"
        "}"
        "#PM3_connectButton {"
        "    background-color: #1b5e20;"
        "    border: 1px solid #00e676;"
        "    color: #ffffff;"
        "    font-weight: bold;"
        "}"
        "#PM3_connectButton:hover {"
        "    background-color: #2e7d32;"
        "    border-color: #69f0ae;"
        "}"
        "#PM3_disconnectButton {"
        "    background-color: #4a1515;"
        "    border: 1px solid #e53935;"
        "    color: #ffcdd2;"
        "}"
        "#PM3_disconnectButton:hover {"
        "    background-color: #6a1b1b;"
        "    border-color: #ef5350;"
        "}"
        "#quickStopTopBtn {"
        "    background-color: #5c1818;"
        "    border: 1px solid #f44336;"
        "    color: #ffffff;"
        "    font-weight: bold;"
        "}"
        "#quickStopTopBtn:hover {"
        "    background-color: #832020;"
        "}"
        "QLineEdit, QSpinBox, QComboBox {"
        "    background-color: #14151a;"
        "    border: 1px solid #303342;"
        "    border-radius: 4px;"
        "    padding: 4px 8px;"
        "    color: #ffffff;"
        "}"
        "QLineEdit:focus, QSpinBox:focus, QComboBox:focus {"
        "    border: 1px solid #00b4d8;"
        "    background-color: #181920;"
        "}"
        "QTableWidget {"
        "    background-color: #131419;"
        "    alternate-background-color: #181920;"
        "    gridline-color: #242632;"
        "    border: 1px solid #282a36;"
        "    border-radius: 4px;"
        "    selection-background-color: rgba(0, 180, 216, 0.35);"
        "    selection-color: #ffffff;"
        "}"
        "QHeaderView::section {"
        "    background-color: #17181f;"
        "    color: #8c8ea0;"
        "    padding: 4px 6px;"
        "    border: 1px solid #242632;"
        "    font-weight: bold;"
        "}"
        "QPlainTextEdit#Raw_outputEdit {"
        "    background-color: #111216;"
        "    color: #e0e0e0;"
        "    border: 1px solid #252733;"
        "    border-radius: 4px;"
        "    font-family: 'DejaVu Sans Mono', 'Consolas', 'Courier New', monospace;"
        "}"
        "QSplitter::handle:vertical {"
        "    background-color: #252733;"
        "    height: 5px;"
        "}"
        "QSplitter::handle:vertical:hover {"
        "    background-color: #00e5ff;"
        "}"
        "QStatusBar {"
        "    background-color: #121318;"
        "    border-top: 1px solid #252733;"
        "    color: #8c8ea0;"
        "}"
        "QScrollBar:vertical {"
        "    background: #14151a;"
        "    width: 9px;"
        "    margin: 0px;"
        "}"
        "QScrollBar::handle:vertical {"
        "    background: #2c2e3d;"
        "    min-height: 20px;"
        "    border-radius: 4px;"
        "}"
        "QScrollBar::handle:vertical:hover {"
        "    background: #00b4d8;"
        "}"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {"
        "    height: 0px;"
        "}"
    );
}

void MainWindow::onAiAskClicked()
{
    bool ok = false;
    QString query = QInputDialog::getText(this, tr("Ask Gemini Agent"),
                                          tr("Enter your question or task for Proxmark3:\n(e.g., 'scan card on antenna and identify vulnerabilities', 'check antenna tuning', 'clone EM410x to T5577')"),
                                          QLineEdit::Normal, "", &ok);
    if (ok && !query.trimmed().isEmpty()) {
        showConsoleDrawer();
        refreshCMD("agent " + query);
        QString promptDisplay = QString("\n[🤖 Gemini Agent] %1\n").arg(query);
        refreshOutput(promptDisplay);
        QString context = ui->Raw_outputEdit->toPlainText().right(2000);
        genai->ask(query, context);
    }
}

void MainWindow::onAiExplainClicked()
{
    showConsoleDrawer();
    QString context = ui->Raw_outputEdit->toPlainText().right(2000);
    if (context.trimmed().isEmpty()) {
        refreshOutput("\n[🤖 Gemini Agent] Console output is currently empty. Run a command like 'hf search', 'lf search', or 'hw tune' first — or ask the agent to scan for you!\n");
        return;
    }
    refreshOutput("\n[🤖 Gemini Agent] Analyzing latest console output & detecting card vulnerabilities...\n");
    genai->explainOutput(context);
}

void MainWindow::onAiStopClicked()
{
    if (m_agentCmdActive) {
        m_agentCmdIdleTimer->stop();
        m_agentCmdHardTimer->stop();
        m_agentCmdActive = false;
        m_agentPendingCallId.clear();
        m_agentPendingToolName.clear();
        m_agentPendingCommand.clear();
        m_agentCapturedOutput.clear();
    }
    m_pendingApprovalCallId.clear();
    m_pendingApprovalToolName.clear();
    m_pendingApprovalArgs = QJsonObject();
    if (agentTab) {
        agentTab->clearPendingApproval();
    }
    genai->stopAgent();
}

void MainWindow::onAiResetClicked()
{
    showConsoleDrawer();
    genai->clearHistory();
}

void MainWindow::onAgentTabPromptRequested(const QString &query, bool includeConsoleContext)
{
    showConsoleDrawer();
    refreshCMD("agent " + query);
    refreshOutput(QString("\n[🤖 Gemini Agent] %1\n").arg(query));
    QString context = includeConsoleContext ? ui->Raw_outputEdit->toPlainText().right(2000) : QString();
    genai->ask(query, context);
}

void MainWindow::onAgentTabRunPm3Command(const QString &command)
{
    QString cmd = command.trimmed();
    if (cmd.isEmpty()) return;
    showConsoleDrawer();
    refreshCMD(cmd);
    if (!pm3state) {
        refreshOutput(QString("[⚠️ Gemini Agent] Proxmark3 is not connected; placed command in input bar: %1\n").arg(cmd));
        ui->Raw_CMDEdit->setText(cmd);
        ui->Raw_CMDEdit->setFocus();
        return;
    }
    util->execCMD(cmd);
}

void MainWindow::onAgentTabApprovalDecided(const QString &callId, bool approved)
{
    if (m_pendingApprovalCallId.isEmpty() || m_pendingApprovalCallId != callId) {
        return;
    }

    QString toolName = m_pendingApprovalToolName;
    QJsonObject args = m_pendingApprovalArgs;
    m_pendingApprovalCallId.clear();
    m_pendingApprovalToolName.clear();
    m_pendingApprovalArgs = QJsonObject();

    if (!approved) {
        QString label = (toolName == "run_pm3_command")
            ? args["command"].toString().trimmed()
            : QString("%1 (hardware apply)").arg(toolName);
        refreshOutput(QString("[⚠️ Gemini Agent] Action denied by user: %1\n").arg(label));
        QJsonObject res;
        res["ok"] = false;
        res["approved"] = false;
        res["action"] = label;
        res["error"] = "User denied permission to execute this hardware action.";
        genai->submitToolResult(callId, toolName, res);
        return;
    }

    if (toolName == "set_lf_t55xx_ui") {
        // Re-run with requiresApproval = false now that the user approved hardware apply
        onAiToolCallRequested(callId, toolName, args, false);
        return;
    }

    executeApprovedPm3Command(callId, toolName, args);
}

void MainWindow::executeApprovedPm3Command(const QString &callId, const QString &toolName, const QJsonObject &arguments)
{
    QString cmd = arguments["command"].toString().trimmed();
    int timeoutMs = arguments.contains("timeout_ms") ? arguments["timeout_ms"].toInt(4000) : 4000;
    if (timeoutMs < 1500) timeoutMs = 1500;
    if (timeoutMs > 30000) timeoutMs = 30000;

    if (!pm3state) {
        QJsonObject res;
        res["ok"] = false;
        res["connected"] = false;
        res["command"] = cmd;
        res["error"] = "Proxmark3 client disconnected before command could execute.";
        genai->submitToolResult(callId, toolName, res);
        return;
    }

    m_agentCmdActive = true;
    m_agentPendingCallId = callId;
    m_agentPendingToolName = toolName;
    m_agentPendingCommand = cmd;
    m_agentCapturedOutput.clear();
    m_agentIdleTimeoutMs = qMin(timeoutMs, 4000);

    refreshCMD(cmd);
    util->execCMD(cmd);

    m_agentCmdIdleTimer->start(m_agentIdleTimeoutMs);
    m_agentCmdHardTimer->start(qMax(timeoutMs * 2, 10000));
}

void MainWindow::onAiAgentLog(const QString &message)
{
    showConsoleDrawer();
    refreshOutput(message + "\n");
}

void MainWindow::onAiAgentStateChanged(bool running)
{
    if (aiStopBtn) {
        aiStopBtn->setVisible(running);
        aiStopBtn->setEnabled(running);
    }
    if (!running && m_agentCmdActive) {
        m_agentCmdIdleTimer->stop();
        m_agentCmdHardTimer->stop();
        m_agentCmdActive = false;
        m_agentPendingCallId.clear();
        m_agentPendingToolName.clear();
        m_agentPendingCommand.clear();
        m_agentCapturedOutput.clear();
    }
}

void MainWindow::onAgentPm3RawOutput(const QString &output)
{
    if (!m_agentCmdActive) return;

    m_agentCapturedOutput.append(output);

    static QRegularExpression ansiRegex("\x1B\\[[0-9;]*[a-zA-Z]");
    QString cleanChunk = output;
    cleanChunk.remove(ansiRegex);

    // If the PM3 interactive prompt returned after some output, finish quickly
    if (m_agentCapturedOutput.length() > m_agentPendingCommand.length() + 4 &&
        (cleanChunk.contains("pm3 -->") || cleanChunk.contains("proxmark3>"))) {
        m_agentCmdIdleTimer->start(350);
    } else {
        m_agentCmdIdleTimer->start(m_agentIdleTimeoutMs);
    }
}

void MainWindow::finishAgentCommandCapture()
{
    if (!m_agentCmdActive) return;

    m_agentCmdIdleTimer->stop();
    m_agentCmdHardTimer->stop();
    m_agentCmdActive = false;

    static QRegularExpression ansiRegex("\x1B\\[[0-9;]*[a-zA-Z]");
    QString cleanOutput = m_agentCapturedOutput;
    cleanOutput.remove(ansiRegex);
    cleanOutput = cleanOutput.trimmed();
    if (cleanOutput.length() > 8000) {
        cleanOutput = cleanOutput.right(8000);
    }

    QJsonObject result;
    result["ok"] = pm3state;
    result["connected"] = pm3state;
    result["command"] = m_agentPendingCommand;
    result["output"] = cleanOutput.isEmpty()
        ? QString("(no output received within timeout)")
        : cleanOutput;
    if (!pm3state) {
        result["error"] = "Proxmark3 disconnected during command execution.";
    }

    QString callId = m_agentPendingCallId;
    QString toolName = m_agentPendingToolName;
    m_agentPendingCallId.clear();
    m_agentPendingToolName.clear();
    m_agentPendingCommand.clear();
    m_agentCapturedOutput.clear();

    genai->submitToolResult(callId, toolName, result);
}

void MainWindow::onAiToolCallRequested(const QString &callId, const QString &toolName, const QJsonObject &arguments, bool requiresApproval)
{
    showConsoleDrawer();

    if (toolName == "get_pm3_status") {
        QJsonObject res;
        res["ok"] = true;
        res["connected"] = pm3state;
        res["client_type"] = (Util::getClientType() == Util::CLIENTTYPE_ICEMAN) ? "Iceman/RRG" : "Official";
        QString workDir = (clientWorkingDir && !clientWorkingDir->path().isEmpty())
            ? clientWorkingDir->absolutePath()
            : QDir::currentPath();
        res["working_dir"] = workDir;
        res["active_tab"] = (ui->funcTab->currentIndex() >= 0)
            ? ui->funcTab->tabText(ui->funcTab->currentIndex())
            : QString();

        QJsonArray tabs;
        for (int i = 0; i < ui->funcTab->count(); ++i) {
            tabs.append(ui->funcTab->tabText(i));
        }
        res["available_tabs"] = tabs;

        QJsonArray ports;
        for (const QSerialPortInfo &info : QSerialPortInfo::availablePorts()) {
            if (!info.isNull()) {
                QJsonObject p;
                p["port"] = info.portName();
                p["description"] = info.description();
                p["manufacturer"] = info.manufacturer();
                ports.append(p);
            }
        }
        res["available_ports"] = ports;

        genai->submitToolResult(callId, toolName, res);
        return;
    }

    if (toolName == "get_console_output") {
        int maxChars = arguments.contains("max_chars") ? arguments["max_chars"].toInt(3000) : 3000;
        if (maxChars < 200) maxChars = 200;
        if (maxChars > 12000) maxChars = 12000;

        QJsonObject res;
        res["ok"] = true;
        res["output"] = ui->Raw_outputEdit->toPlainText().right(maxChars);
        genai->submitToolResult(callId, toolName, res);
        return;
    }

    if (toolName == "switch_gui_tab") {
        QString target = arguments["tab_name"].toString().trimmed();
        QString targetLower = target.toLower();
        QJsonArray availableTabs;
        int matchedIdx = -1;

        for (int i = 0; i < ui->funcTab->count(); ++i) {
            QString tabText = ui->funcTab->tabText(i);
            availableTabs.append(tabText);
            QString tabLower = tabText.toLower();
            if (matchedIdx == -1 && !targetLower.isEmpty()) {
                if (tabLower == targetLower || tabLower.contains(targetLower) ||
                    (targetLower == "hw" && tabLower.contains("hardware")) ||
                    (targetLower == "t55" && tabLower.contains("t55"))) {
                    matchedIdx = i;
                }
            }
        }

        QJsonObject res;
        res["available_tabs"] = availableTabs;
        if (matchedIdx != -1) {
            ui->funcTab->setCurrentIndex(matchedIdx);
            res["ok"] = true;
            res["switched_to"] = ui->funcTab->tabText(matchedIdx);
        } else {
            res["ok"] = false;
            res["error"] = QString("No tab matched '%1'.").arg(target);
        }
        genai->submitToolResult(callId, toolName, res);
        return;
    }

    if (toolName == "list_workspace_files") {
        QString pattern = arguments["pattern"].toString().trimmed();
        if (pattern.isEmpty()) pattern = "*";

        QDir dir = (clientWorkingDir && clientWorkingDir->exists() && !clientWorkingDir->path().isEmpty())
            ? *clientWorkingDir
            : QDir::current();

        QFileInfoList entries = dir.entryInfoList(QStringList() << pattern, QDir::Files | QDir::Readable, QDir::Time);
        QJsonArray files;
        int count = 0;
        for (const QFileInfo &fi : entries) {
            if (count++ >= 100) break;
            QJsonObject f;
            f["name"] = fi.fileName();
            f["size_bytes"] = static_cast<qint64>(fi.size());
            f["modified"] = fi.lastModified().toString(Qt::ISODate);
            files.append(f);
        }

        QJsonObject res;
        res["ok"] = true;
        res["directory"] = dir.absolutePath();
        res["pattern"] = pattern;
        res["files"] = files;
        genai->submitToolResult(callId, toolName, res);
        return;
    }

    if (toolName == "read_dump_file_info") {
        QString filename = arguments["filename"].toString().trimmed();
        QDir baseDir = (clientWorkingDir && clientWorkingDir->exists() && !clientWorkingDir->path().isEmpty())
            ? *clientWorkingDir
            : QDir::current();

        QJsonObject res;
        if (filename.isEmpty() || filename.contains("..") || QFileInfo(filename).isAbsolute()) {
            res["ok"] = false;
            res["error"] = "Invalid filename. Provide a relative filename inside the Proxmark3 working directory.";
            genai->submitToolResult(callId, toolName, res);
            return;
        }

        QFileInfo fi(baseDir.filePath(filename));
        QString canonicalBase = QFileInfo(baseDir.absolutePath()).canonicalFilePath();
        QString canonicalTarget = fi.canonicalFilePath();
        if (!fi.exists() || !fi.isFile() || canonicalTarget.isEmpty() ||
            !canonicalTarget.startsWith(canonicalBase + "/")) {
            res["ok"] = false;
            res["error"] = QString("File not found in working directory: %1").arg(filename);
            genai->submitToolResult(callId, toolName, res);
            return;
        }

        QFile file(canonicalTarget);
        if (!file.open(QIODevice::ReadOnly)) {
            res["ok"] = false;
            res["error"] = QString("Unable to open file: %1").arg(file.errorString());
            genai->submitToolResult(callId, toolName, res);
            return;
        }

        QByteArray data = file.read(4096);
        file.close();

        bool isBinary = false;
        for (int i = 0; i < data.size(); ++i) {
            unsigned char ch = static_cast<unsigned char>(data[i]);
            if (ch == 0 || (ch < 0x09) || (ch > 0x0D && ch < 0x20)) {
                isBinary = true;
                break;
            }
        }

        res["ok"] = true;
        res["filename"] = fi.fileName();
        res["size_bytes"] = static_cast<qint64>(fi.size());
        res["truncated"] = (fi.size() > 4096);
        res["format"] = isBinary ? "binary" : "text";
        if (isBinary) {
            QString hex = QString::fromLatin1(data.left(1024).toHex(' ')).toUpper();
            res["hex_preview"] = hex;
        } else {
            res["text_preview"] = QString::fromUtf8(data);
        }
        genai->submitToolResult(callId, toolName, res);
        return;
    }

    if (toolName == "run_pm3_command") {
        QString cmd = arguments["command"].toString().trimmed();
        QString reason = arguments["reason"].toString().trimmed();

        if (cmd.isEmpty()) {
            QJsonObject res;
            res["ok"] = false;
            res["error"] = "Empty Proxmark3 command.";
            genai->submitToolResult(callId, toolName, res);
            return;
        }

        if (!pm3state) {
            QJsonObject res;
            res["ok"] = false;
            res["connected"] = false;
            res["command"] = cmd;
            res["error"] = "Proxmark3 client is not connected. Ask the user to connect their Proxmark3 hardware first.";
            genai->submitToolResult(callId, toolName, res);
            return;
        }

        if (requiresApproval) {
            if (agentTab) {
                m_pendingApprovalCallId = callId;
                m_pendingApprovalToolName = toolName;
                m_pendingApprovalArgs = arguments;
                ui->funcTab->setCurrentWidget(agentTab);
                agentTab->requestToolApproval(callId, toolName, arguments);
                return;
            }

            QString promptText = tr("Gemini Agent requests permission to run this Proxmark3 command:\n\n"
                                    "Command:  %1\n%2\n"
                                    "This command may write, modify, clone, or run an attack against a card/device.\n"
                                    "Allow execution?")
                                    .arg(cmd, reason.isEmpty() ? QString() : tr("Reason:   %1\n").arg(reason));

            QMessageBox::StandardButton choice = QMessageBox::question(
                this,
                tr("Approve Gemini Agent Command"),
                promptText,
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No);

            if (choice != QMessageBox::Yes) {
                refreshOutput(QString("[⚠️ Gemini Agent] Command denied by user: %1\n").arg(cmd));
                QJsonObject res;
                res["ok"] = false;
                res["approved"] = false;
                res["command"] = cmd;
                res["error"] = "User denied permission to execute this command.";
                genai->submitToolResult(callId, toolName, res);
                return;
            }
        }

        executeApprovedPm3Command(callId, toolName, arguments);
        return;
    }

    if (toolName == "get_mifare_state") {
        bool includeBlocks = arguments["include_blocks"].toBool(false);
        int sectorFilter = arguments.contains("sector") ? arguments["sector"].toInt(-1) : -1;
        QJsonObject res = mifare ? mifare->exportAgentState(includeBlocks, sectorFilter) : QJsonObject{{"ok", false}, {"error", "Mifare module unavailable"}};
        genai->submitToolResult(callId, toolName, res);
        return;
    }

    if (toolName == "set_mifare_key") {
        QJsonObject res;
        if (!mifare) {
            res["ok"] = false;
            res["error"] = "Mifare module unavailable.";
            genai->submitToolResult(callId, toolName, res);
            return;
        }

        QStringList appliedActions;

        if (arguments.contains("card_type")) {
            QString ct = arguments["card_type"].toString().trimmed().toLower();
            int typeId = -1;
            if (ct == "mini" || ct == "0") typeId = 0;
            else if (ct == "1k" || ct == "1") typeId = 1;
            else if (ct == "2k" || ct == "2") typeId = 2;
            else if (ct == "4k" || ct == "4") typeId = 4;

            if (typeId != -1) {
                if (MFCardTypeBtnGroup && MFCardTypeBtnGroup->button(typeId)) {
                    MFCardTypeBtnGroup->blockSignals(true);
                    MFCardTypeBtnGroup->button(typeId)->setChecked(true);
                    MFCardTypeBtnGroup->blockSignals(false);
                }
                mifare->setCardType(typeId);
                MF_widgetReset();
                appliedActions << QString("card_type=%1").arg(mifare->getCardType().typeText);
            }
        }

        if (arguments.contains("load_file") && !arguments["load_file"].toString().trimmed().isEmpty()) {
            QString filename = arguments["load_file"].toString().trimmed();
            QDir baseDir = (clientWorkingDir && clientWorkingDir->exists() && !clientWorkingDir->path().isEmpty())
                ? *clientWorkingDir
                : QDir::current();
            QFileInfo fi(baseDir.filePath(filename));
            QString canonicalBase = QFileInfo(baseDir.absolutePath()).canonicalFilePath();
            QString canonicalTarget = fi.canonicalFilePath();
            if (filename.contains("..") || QFileInfo(filename).isAbsolute() ||
                !fi.exists() || !fi.isFile() || !canonicalTarget.startsWith(canonicalBase + "/")) {
                res["ok"] = false;
                res["error"] = QString("File not found in working directory: %1").arg(filename);
                genai->submitToolResult(callId, toolName, res);
                return;
            }
            bool loaded = mifare->data_loadKeyFile(canonicalTarget);
            if (!loaded) {
                loaded = mifare->data_loadDataFile(canonicalTarget);
            }
            if (!loaded) {
                res["ok"] = false;
                res["error"] = QString("Failed to parse Mifare key or dump file: %1").arg(filename);
                genai->submitToolResult(callId, toolName, res);
                return;
            }
            mifare->data_syncWithKeyWidget(true);
            mifare->data_syncWithDataWidget(true);
            appliedActions << QString("loaded=%1").arg(fi.fileName());
        }

        if (arguments.contains("key")) {
            QString key = arguments["key"].toString().trimmed().toUpper();
            if (!Mifare::data_isKeyValid(key)) {
                res["ok"] = false;
                res["error"] = QString("Invalid Mifare key '%1'. Expected 12 hexadecimal characters.").arg(key);
                genai->submitToolResult(callId, toolName, res);
                return;
            }
            int sector = arguments.contains("sector") ? arguments["sector"].toInt(-1) : -1;
            QString kt = arguments.contains("key_type") ? arguments["key_type"].toString().trimmed().toUpper() : "AB";
            int maxSec = mifare->getCardType().sector_size;

            if (sector < 0) {
                for (int s = 0; s < maxSec; ++s) {
                    if (kt == "A" || kt == "AB") mifare->data_setKey(s, Mifare::KEY_A, key);
                    if (kt == "B" || kt == "AB") mifare->data_setKey(s, Mifare::KEY_B, key);
                }
                mifare->data_syncWithKeyWidget(true);
                appliedActions << QString("all_sectors_%1=%2").arg(kt, key);
            } else if (sector < maxSec) {
                if (kt == "A" || kt == "AB") {
                    mifare->data_setKey(sector, Mifare::KEY_A, key);
                    mifare->data_syncWithKeyWidget(false, sector, Mifare::KEY_A);
                }
                if (kt == "B" || kt == "AB") {
                    mifare->data_setKey(sector, Mifare::KEY_B, key);
                    mifare->data_syncWithKeyWidget(false, sector, Mifare::KEY_B);
                }
                appliedActions << QString("sector_%1_%2=%3").arg(sector).arg(kt, key);
            } else {
                res["ok"] = false;
                res["error"] = QString("Sector %1 out of range for %2 (0-%3).").arg(sector).arg(mifare->getCardType().typeText).arg(maxSec - 1);
                genai->submitToolResult(callId, toolName, res);
                return;
            }
        }

        res["ok"] = !appliedActions.isEmpty();
        res["applied"] = appliedActions.join(", ");
        if (appliedActions.isEmpty()) {
            res["error"] = "No valid card_type, key, or load_file parameter provided.";
        }
        genai->submitToolResult(callId, toolName, res);
        return;
    }

    if (toolName == "get_emv_card_state") {
        bool includeTlv = arguments.contains("include_tlv") ? arguments["include_tlv"].toBool(true) : true;
        QJsonObject res = emvTab ? emvTab->exportAgentState(includeTlv) : QJsonObject{{"ok", false}, {"error", "EMV tab unavailable"}};
        genai->submitToolResult(callId, toolName, res);
        return;
    }

    if (toolName == "emv_action") {
        QJsonObject res;
        if (!emvTab) {
            res["ok"] = false;
            res["error"] = "EMV tab unavailable.";
            genai->submitToolResult(callId, toolName, res);
            return;
        }

        QString action = arguments["action"].toString().trimmed().toLower();
        ui->funcTab->setCurrentWidget(emvTab);

        if (action == "load_dump") {
            QString filename = arguments["filename"].toString().trimmed();
            QDir baseDir = (clientWorkingDir && clientWorkingDir->exists() && !clientWorkingDir->path().isEmpty())
                ? *clientWorkingDir
                : QDir::current();
            QFileInfo fi(baseDir.filePath(filename));
            QString canonicalBase = QFileInfo(baseDir.absolutePath()).canonicalFilePath();
            QString canonicalTarget = fi.canonicalFilePath();
            if (filename.isEmpty() || filename.contains("..") || QFileInfo(filename).isAbsolute() ||
                !fi.exists() || !fi.isFile() || !canonicalTarget.startsWith(canonicalBase + "/")) {
                res["ok"] = false;
                res["error"] = QString("EMV dump file not found in working directory: %1").arg(filename);
                genai->submitToolResult(callId, toolName, res);
                return;
            }
            emvTab->loadDumpFile(canonicalTarget);
            res = emvTab->exportAgentState(true);
            res["action"] = "load_dump";
            genai->submitToolResult(callId, toolName, res);
            return;
        }

        if (!pm3state) {
            res["ok"] = false;
            res["connected"] = false;
            res["error"] = "Proxmark3 client is not connected. Connect hardware before running live EMV actions.";
            genai->submitToolResult(callId, toolName, res);
            return;
        }

        if (action == "scan_live") {
            emvTab->onScanLiveClicked();
            res["ok"] = true;
            res["action"] = "scan_live";
            res["note"] = "Triggered live EMV scan in EMV Smartcard tab. Use get_console_output or get_emv_card_state to inspect results.";
        } else if (action == "search_applets") {
            emvTab->onSearchAppletsClicked();
            res["ok"] = true;
            res["action"] = "search_applets";
            res["note"] = "Triggered EMV applet search in EMV Smartcard tab.";
        } else if (action == "card_info") {
            emvTab->onCardInfoClicked();
            res["ok"] = true;
            res["action"] = "card_info";
            res["note"] = "Triggered ISO14443-A/EMV card info check in EMV Smartcard tab.";
        } else {
            res["ok"] = false;
            res["error"] = QString("Unknown EMV action '%1'. Expected scan_live, search_applets, card_info, or load_dump.").arg(action);
        }
        genai->submitToolResult(callId, toolName, res);
        return;
    }

    if (toolName == "get_lf_config_state") {
        QJsonObject res;
        res["ok"] = true;
        if (lf) {
            LF::LFConfig cfg = lf->getCurrentConfig();
            QJsonObject lfObj;
            lfObj["divisor"] = static_cast<int>(cfg.divisor);
            lfObj["frequency_khz"] = static_cast<double>(LF::divisor2Freq(cfg.divisor));
            lfObj["bits_per_sample"] = static_cast<int>(cfg.bitsPerSample);
            lfObj["decimation"] = static_cast<int>(cfg.decimation);
            lfObj["averaging"] = cfg.averaging;
            lfObj["trigger_threshold"] = static_cast<int>(cfg.triggerThreshold);
            lfObj["samples_to_skip"] = static_cast<int>(cfg.samplesToSkip);
            res["lf_config"] = lfObj;
        }
        if (t55xxTab) {
            QJsonObject t55Obj;
            t55Obj["em410x_id"] = t55xxTab->getEm410xId();
            t55Obj["target_chip"] = t55xxTab->getTargetChip();
            res["t55xx"] = t55Obj;
        }
        genai->submitToolResult(callId, toolName, res);
        return;
    }

    if (toolName == "set_lf_t55xx_ui") {
        bool applyHw = arguments["apply_to_hardware"].toBool(false);
        if (applyHw && requiresApproval && agentTab) {
            m_pendingApprovalCallId = callId;
            m_pendingApprovalToolName = toolName;
            m_pendingApprovalArgs = arguments;
            QJsonObject displayArgs = arguments;
            displayArgs["command"] = QString("lf config (freq=%1 kHz)").arg(arguments["lf_freq_khz"].toDouble(125.0), 0, 'f', 2);
            ui->funcTab->setCurrentWidget(agentTab);
            agentTab->requestToolApproval(callId, toolName, displayArgs);
            return;
        }

        QJsonObject res;
        QStringList changes;

        if (arguments.contains("lf_freq_khz") && lf) {
            double freqKhz = arguments["lf_freq_khz"].toDouble(125.0);
            uint8_t divisor = LF::freq2Divisor(static_cast<float>(freqKhz));
            ui->LF_LFConf_freqDivisorBox->setValue(static_cast<int>(divisor));
            changes << QString("lf_freq=%1 kHz (divisor=%2)").arg(LF::divisor2Freq(divisor), 0, 'f', 2).arg(divisor);
            if (applyHw) {
                if (pm3state) {
                    LF::LFConfig cfg = lf->getCurrentConfig();
                    cfg.divisor = divisor;
                    lf->setLFConfig(cfg);
                    changes << "applied_to_hardware";
                } else {
                    res["warning"] = "Proxmark3 disconnected; updated LF tab UI only.";
                }
            }
        }

        if (arguments.contains("em410x_id") && t55xxTab) {
            QString emId = arguments["em410x_id"].toString().trimmed().toUpper();
            static QRegularExpression emHexRegex("^[0-9A-F]{10}$");
            if (!emHexRegex.match(emId).hasMatch()) {
                res["ok"] = false;
                res["error"] = QString("Invalid EM410x ID '%1'. Expected 10 hexadecimal characters.").arg(emId);
                genai->submitToolResult(callId, toolName, res);
                return;
            }
            t55xxTab->setEm410xId(emId);
            changes << QString("t55xx_em410x_id=%1").arg(emId);
        }

        if (arguments.contains("t55xx_chip") && t55xxTab) {
            QString chip = arguments["t55xx_chip"].toString().trimmed().toLower();
            t55xxTab->setTargetChip(chip);
            changes << QString("t55xx_chip=%1").arg(t55xxTab->getTargetChip());
        }

        res["ok"] = !changes.isEmpty();
        res["updated"] = changes.join(", ");
        if (changes.isEmpty()) {
            res["error"] = "Provide at least one of lf_freq_khz, em410x_id, or t55xx_chip.";
        }
        genai->submitToolResult(callId, toolName, res);
        return;
    }

    QJsonObject res;
    res["ok"] = false;
    res["error"] = QString("Unknown tool: %1").arg(toolName);
    genai->submitToolResult(callId, toolName, res);
}

void MainWindow::onAiResponseReady(const QString &response, const QStringList &suggestedCommands)
{
    QString header = (genai->backendType() == GenAICopilot::BACKEND_GEMINI && genai->agentMode())
        ? QString("[🤖 Gemini Agent]\n%1\n").arg(response)
        : QString("[🤖 GenAI Copilot]\n%1\n").arg(response);
    refreshOutput(header);

    if (!suggestedCommands.isEmpty()) {
        for (const QString &c : suggestedCommands) {
            refreshOutput(QString("[💡 Suggested Command]: %1\n").arg(c));
        }
        ui->Raw_CMDEdit->setText(suggestedCommands.first());
        ui->Raw_CMDEdit->setFocus();
        ui->Raw_CMDEdit->selectAll();
    }
    setStatusBar(programStatusBar, tr("Gemini Agent response complete"));
}

void MainWindow::onAiThinking(const QString &statusMsg)
{
    setStatusBar(programStatusBar, statusMsg);
}

void MainWindow::setupGenAISettings()
{
    QLayout* sLayout = ui->settingsTab->layout();
    if (!sLayout) return;

    QGroupBox* aiGroup = new QGroupBox(tr("🤖 Gemini Agent && GenAI Copilot Configuration"), ui->settingsTab);
    QVBoxLayout* gLayout = new QVBoxLayout(aiGroup);
    gLayout->setSpacing(8);

    QHBoxLayout* row1 = new QHBoxLayout();
    QLabel* lblBackend = new QLabel(tr("Backend Engine:"), aiGroup);
    QComboBox* comboBackend = new QComboBox(aiGroup);
    comboBackend->addItem(tr("Google Gemini (Native Agentic API)"), static_cast<int>(GenAICopilot::BACKEND_GEMINI));
    comboBackend->addItem(tr("Built-in Offline RFID Expert (Zero Config)"), static_cast<int>(GenAICopilot::BACKEND_BUILTIN));
    comboBackend->addItem(tr("Local Ollama (http://localhost:11434)"), static_cast<int>(GenAICopilot::BACKEND_OLLAMA));
    comboBackend->addItem(tr("Custom OpenAI-Compatible API"), static_cast<int>(GenAICopilot::BACKEND_OPENAI));
    int currentBackendIdx = comboBackend->findData(static_cast<int>(genai->backendType()));
    comboBackend->setCurrentIndex(currentBackendIdx >= 0 ? currentBackendIdx : 0);
    row1->addWidget(lblBackend);
    row1->addWidget(comboBackend, 1);
    gLayout->addLayout(row1);

    QHBoxLayout* row2 = new QHBoxLayout();
    QLabel* lblEndpoint = new QLabel(tr("API Endpoint:"), aiGroup);
    QLineEdit* editEndpoint = new QLineEdit(genai->endpointUrl(), aiGroup);
    row2->addWidget(lblEndpoint);
    row2->addWidget(editEndpoint, 1);
    gLayout->addLayout(row2);

    QHBoxLayout* row3 = new QHBoxLayout();
    QLabel* lblModel = new QLabel(tr("Model Name:"), aiGroup);
    QLineEdit* editModel = new QLineEdit(genai->modelName(), aiGroup);
    row3->addWidget(lblModel);
    row3->addWidget(editModel, 1);
    gLayout->addLayout(row3);

    QHBoxLayout* row4 = new QHBoxLayout();
    QLabel* lblKey = new QLabel(tr("API Key:"), aiGroup);
    QLineEdit* editKey = new QLineEdit(genai->apiKey(), aiGroup);
    editKey->setEchoMode(QLineEdit::Password);
    editKey->setPlaceholderText(tr("Gemini API Key (or set GEMINI_API_KEY env var)"));
    row4->addWidget(lblKey);
    row4->addWidget(editKey, 1);
    gLayout->addLayout(row4);

    // Agentic configuration row
    QHBoxLayout* rowAgent = new QHBoxLayout();
    QCheckBox* chkAgentMode = new QCheckBox(tr("Enable Agentic Mode (Autonomous Tool && PM3 Execution)"), aiGroup);
    chkAgentMode->setChecked(genai->agentMode());
    rowAgent->addWidget(chkAgentMode);
    rowAgent->addStretch(1);
    gLayout->addLayout(rowAgent);

    QHBoxLayout* rowPolicy = new QHBoxLayout();
    QLabel* lblPolicy = new QLabel(tr("Command Approval:"), aiGroup);
    QComboBox* comboPolicy = new QComboBox(aiGroup);
    comboPolicy->addItem(tr("Confirm write / attack commands (Recommended)"), static_cast<int>(GenAICopilot::APPROVAL_CONFIRM_WRITE));
    comboPolicy->addItem(tr("Auto-execute all PM3 commands (Full Auto)"), static_cast<int>(GenAICopilot::APPROVAL_AUTO_ALL));
    comboPolicy->addItem(tr("Confirm every PM3 command"), static_cast<int>(GenAICopilot::APPROVAL_CONFIRM_ALL));
    int currentPolicyIdx = comboPolicy->findData(static_cast<int>(genai->approvalPolicy()));
    comboPolicy->setCurrentIndex(currentPolicyIdx >= 0 ? currentPolicyIdx : 0);

    QLabel* lblMaxSteps = new QLabel(tr("Max Steps:"), aiGroup);
    QSpinBox* spinMaxSteps = new QSpinBox(aiGroup);
    spinMaxSteps->setRange(1, 25);
    spinMaxSteps->setValue(genai->maxAgentSteps());
    spinMaxSteps->setToolTip(tr("Maximum autonomous tool-calling iterations per request"));

    rowPolicy->addWidget(lblPolicy);
    rowPolicy->addWidget(comboPolicy, 1);
    rowPolicy->addWidget(lblMaxSteps);
    rowPolicy->addWidget(spinMaxSteps);
    gLayout->addLayout(rowPolicy);

    QLabel* lblEnvHint = new QLabel(aiGroup);
    bool hasEnvKey = !QString::fromUtf8(qgetenv("GEMINI_API_KEY")).trimmed().isEmpty();
    lblEnvHint->setText(hasEnvKey
        ? tr("✓ GEMINI_API_KEY environment variable detected (used automatically when API Key field is blank).")
        : tr("Tip: Use 'agent <task>' or '? <question>' in the console. Set GEMINI_API_KEY or paste your key above."));
    lblEnvHint->setStyleSheet(hasEnvKey ? "color: #00e676; font-size: 9pt;" : "color: #8c8ea0; font-size: 9pt;");
    gLayout->addWidget(lblEnvHint);

    QHBoxLayout* row5 = new QHBoxLayout();
    QPushButton* btnSave = new QPushButton(tr("💾 Save AI Settings"), aiGroup);
    QPushButton* btnTest = new QPushButton(tr("⚡ Test Connection"), aiGroup);
    QPushButton* btnResetMem = new QPushButton(tr("🧹 Clear Agent Memory"), aiGroup);
    row5->addWidget(btnSave);
    row5->addWidget(btnTest);
    row5->addWidget(btnResetMem);
    row5->addStretch(1);
    gLayout->addLayout(row5);

    auto updateBackendFields = [=](GenAICopilot::BackendType backend, bool applyDefaults) {
        if (backend == GenAICopilot::BACKEND_BUILTIN) {
            editEndpoint->setEnabled(false);
            editModel->setEnabled(false);
            editKey->setEnabled(false);
            chkAgentMode->setEnabled(false);
            comboPolicy->setEnabled(false);
            spinMaxSteps->setEnabled(false);
        } else if (backend == GenAICopilot::BACKEND_OLLAMA) {
            editEndpoint->setEnabled(true);
            editModel->setEnabled(true);
            editKey->setEnabled(false);
            chkAgentMode->setEnabled(false);
            comboPolicy->setEnabled(false);
            spinMaxSteps->setEnabled(false);
            if (applyDefaults) {
                if (editEndpoint->text().isEmpty() || editEndpoint->text().contains("openai.com") || editEndpoint->text().contains("googleapis.com")) {
                    editEndpoint->setText(GenAICopilot::defaultEndpointFor(GenAICopilot::BACKEND_OLLAMA));
                }
                if (editModel->text().isEmpty() || editModel->text().startsWith("gemini") || editModel->text().startsWith("gpt-")) {
                    editModel->setText(GenAICopilot::defaultModelFor(GenAICopilot::BACKEND_OLLAMA));
                }
            }
        } else if (backend == GenAICopilot::BACKEND_GEMINI) {
            editEndpoint->setEnabled(true);
            editModel->setEnabled(true);
            editKey->setEnabled(true);
            editKey->setPlaceholderText(tr("Gemini API Key (or set GEMINI_API_KEY env var)"));
            chkAgentMode->setEnabled(true);
            comboPolicy->setEnabled(chkAgentMode->isChecked());
            spinMaxSteps->setEnabled(chkAgentMode->isChecked());
            if (applyDefaults) {
                if (editEndpoint->text().isEmpty() || editEndpoint->text().contains("11434") || editEndpoint->text().contains("openai.com")) {
                    editEndpoint->setText(GenAICopilot::defaultEndpointFor(GenAICopilot::BACKEND_GEMINI));
                }
                if (editModel->text().isEmpty() || editModel->text().startsWith("llama") || editModel->text().startsWith("gpt-") || editModel->text() == "builtin-rfid-expert") {
                    editModel->setText(GenAICopilot::defaultModelFor(GenAICopilot::BACKEND_GEMINI));
                }
            }
        } else {
            // BACKEND_OPENAI
            editEndpoint->setEnabled(true);
            editModel->setEnabled(true);
            editKey->setEnabled(true);
            editKey->setPlaceholderText(tr("OpenAI / Compatible API Key"));
            chkAgentMode->setEnabled(true);
            comboPolicy->setEnabled(chkAgentMode->isChecked());
            spinMaxSteps->setEnabled(chkAgentMode->isChecked());
            if (applyDefaults) {
                if (editEndpoint->text().isEmpty() || editEndpoint->text().contains("11434") || editEndpoint->text().contains("generativelanguage.googleapis.com")) {
                    editEndpoint->setText(GenAICopilot::defaultEndpointFor(GenAICopilot::BACKEND_OPENAI));
                }
                if (editModel->text().isEmpty() || editModel->text().startsWith("llama") || editModel->text().startsWith("gemini") || editModel->text() == "builtin-rfid-expert") {
                    editModel->setText(GenAICopilot::defaultModelFor(GenAICopilot::BACKEND_OPENAI));
                }
            }
        }
    };

    connect(comboBackend, QOverload<int>::of(&QComboBox::currentIndexChanged), [=](int) {
        GenAICopilot::BackendType b = static_cast<GenAICopilot::BackendType>(comboBackend->currentData().toInt());
        updateBackendFields(b, true);
    });

    connect(chkAgentMode, &QCheckBox::toggled, [=](bool checked) {
        GenAICopilot::BackendType b = static_cast<GenAICopilot::BackendType>(comboBackend->currentData().toInt());
        bool supportsAgent = (b == GenAICopilot::BACKEND_GEMINI || b == GenAICopilot::BACKEND_OPENAI);
        comboPolicy->setEnabled(supportsAgent && checked);
        spinMaxSteps->setEnabled(supportsAgent && checked);
    });

    updateBackendFields(genai->backendType(), false);

    auto applyUiToGenai = [=]() {
        genai->setBackendType(static_cast<GenAICopilot::BackendType>(comboBackend->currentData().toInt()));
        genai->setEndpointUrl(editEndpoint->text().trimmed());
        genai->setModelName(editModel->text().trimmed());
        genai->setApiKey(editKey->text().trimmed());
        genai->setAgentMode(chkAgentMode->isChecked());
        genai->setApprovalPolicy(static_cast<GenAICopilot::ApprovalPolicy>(comboPolicy->currentData().toInt()));
        genai->setMaxAgentSteps(spinMaxSteps->value());
        if (agentTab) {
            agentTab->syncFromCopilot();
        }
    };

    connect(btnSave, &QPushButton::clicked, [=]() {
        applyUiToGenai();
        genai->saveSettings(settings);
        QMessageBox::information(this, tr("AI Settings"), tr("Gemini Agent & GenAI Copilot settings saved successfully!"));
    });

    connect(btnTest, &QPushButton::clicked, [=]() {
        applyUiToGenai();
        genai->testConnection();
    });

    connect(btnResetMem, &QPushButton::clicked, this, &MainWindow::onAiResetClicked);

    connect(genai, &GenAICopilot::testConnectionResult, this, [this](bool success, const QString& msg) {
        if (success) {
            QMessageBox::information(this, tr("AI Test Successful"), msg);
        } else {
            QMessageBox::warning(this, tr("AI Test Failed"), msg);
        }
    });

    sLayout->addWidget(aiGroup);
}


