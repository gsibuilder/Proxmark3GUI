#include "t55xxtab.h"
#include "ui_t55xxtab.h"
#include <QFrame>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QPushButton>

T55xxTab::T55xxTab(Util *addr, QWidget *parent) :
    QWidget(parent),
    ui(new Ui::T55xxTab)
{
    ui->setupUi(this);
    util = addr;
    setupAiBar();
}

T55xxTab::~T55xxTab()
{
    delete ui;
}

void T55xxTab::setupAiBar()
{
    QVBoxLayout *mainLayout = qobject_cast<QVBoxLayout*>(layout());
    if (!mainLayout) return;

    QFrame *aiBar = new QFrame(this);
    aiBar->setStyleSheet("QFrame { background-color: #191728; border: 1px solid #5e35b1; border-radius: 6px; }");
    QHBoxLayout *h = new QHBoxLayout(aiBar);
    h->setContentsMargins(10, 6, 10, 6);
    h->setSpacing(8);

    QLabel *lbl = new QLabel(tr("<b>🤖 AI T55xx Copilot:</b>"), aiBar);
    lbl->setStyleSheet("color: #e040fb; border: none;");
    h->addWidget(lbl);

    QPushButton *btnDetect = new QPushButton(tr("🔎 AI Detect && Decode Block 0"), aiBar);
    btnDetect->setStyleSheet("background-color: #311b92; border: 1px solid #7c4dff; color: #ffffff; font-weight: bold; padding: 4px 10px;");
    connect(btnDetect, &QPushButton::clicked, this, [this]() {
        emit aiAssistRequested(
            "Inspect the T55xx chip on the LF antenna: check `get_lf_config_state`, run `lf t55xx detect` and `lf t55xx info`, "
            "decode Block 0 configuration (modulation, bitrate, password mode, max block), and flag whether the tag is password-locked or misconfigured.");
    });
    h->addWidget(btnDetect);

    QPushButton *btnClone = new QPushButton(tr("🏷️ AI Guided EM410x Clone"), aiBar);
    btnClone->setStyleSheet("background-color: #4a148c; border: 1px solid #aa00ff; color: #ffffff; font-weight: bold; padding: 4px 10px;");
    connect(btnClone, &QPushButton::clicked, this, [this]() {
        QString curId = getEm410xId();
        QString chip = getTargetChip();
        QString prompt = curId.isEmpty()
            ? QString("Guide an EM410x to %1 clone: run `lf search` to read the source EM410x tag, populate its ID in the T55xx tab with `set_lf_t55xx_ui`, and provide/prepare the exact cloning command.").arg(chip)
            : QString("Prepare to clone EM410x ID `%1` onto a `%2` chip: verify the tag on the antenna with `lf t55xx detect` first, ensure Block 0 is clean/unlocked, and request approval before executing the clone command.").arg(curId, chip);
        emit aiAssistRequested(prompt);
    });
    h->addWidget(btnClone);

    QPushButton *btnRecover = new QPushButton(tr("🔓 AI Password / Wipe Helper"), aiBar);
    connect(btnRecover, &QPushButton::clicked, this, [this]() {
        emit aiAssistRequested(
            "Help diagnose and recover a T5577/T5555 tag: run `lf t55xx detect` to check if the chip responds or appears password-protected/bricked, "
            "explain safe recovery options (`lf t55xx chk`, `lf t55xx wipe`, `lf t55xx restore`), and ask before any write/wipe command.");
    });
    h->addWidget(btnRecover);

    h->addStretch(1);
    mainLayout->insertWidget(0, aiBar);
}

void T55xxTab::setConfigMap(const QVariantMap &configMap)
{
    this->configMap = configMap;
}

void T55xxTab::setGUIState(bool st)
{
    ui->cloneGroupBox->setEnabled(st);
    emit setParentGUIState(st);
}

void T55xxTab::on_Clone_EM410xReadButton_clicked()
{
    setGUIState(false);

    QVariantMap config = configMap["clone em410x"].toMap();
    QString result;
    QRegularExpressionMatch reMatch;

    result = util->execCMDWithOutput(
                 config["read"].toString(),
                 Util::ReturnTrigger(6000, {config["successful read flag"].toString()}));
    if(result.isEmpty())
    {
        setGUIState(true);
        return;
    }
    reMatch = QRegularExpression(config["pattern"].toString()).match(result);
    ui->Clone_EM410xIDEdit->setText(reMatch.captured());

    setGUIState(true);
}

void T55xxTab::on_Clone_EM410xCloneButton_clicked()
{
    if(ui->Clone_EM410xIDEdit->text().isEmpty())
        return;
    setGUIState(false);

    QVariantMap config = configMap["clone em410x"].toMap();
    QString cmd = config["clone cmd"].toString();
    cmd.replace("<id>", ui->Clone_EM410xIDEdit->text());
    if(ui->Clone_T5555Button->isChecked())
        cmd.replace("<type>", config["t5555 flag"].toString());
    else
        cmd.replace("<type>", config["t55x7 flag"].toString());
    util->execCMD(cmd);
    Util::gotoRawTab();

    setGUIState(true);
}

QString T55xxTab::getEm410xId() const
{
    return ui->Clone_EM410xIDEdit->text().trimmed();
}

void T55xxTab::setEm410xId(const QString &id)
{
    ui->Clone_EM410xIDEdit->setText(id.trimmed().toUpper());
}

QString T55xxTab::getTargetChip() const
{
    return ui->Clone_T5555Button->isChecked() ? "t5555" : "t55x7";
}

void T55xxTab::setTargetChip(const QString &chip)
{
    if (chip.trimmed().toLower() == "t5555") {
        ui->Clone_T5555Button->setChecked(true);
    } else {
        ui->Clone_T55x7Button->setChecked(true);
    }
}


