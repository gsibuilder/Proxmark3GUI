#include "ui/mainwindow.h"

#include <QApplication>
#include <QSettings>
#include <QTranslator>
#include <QMessageBox>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

int main(int argc, char *argv[])
{
    // A trick to handle non-ascii path
    // The application cannot find the plugins when the path contains non ascii characters.
    // However, the plugins will be load after creating MainWindow(or QApplication?).
    // QDir will handle the path correctly.
    QDir* pluginDir = new QDir;
    if(pluginDir->cd("plugins")) // has plugins folder
    {
        qputenv("QT_PLUGIN_PATH", pluginDir->absolutePath().toLocal8Bit());
    }
    delete pluginDir;

    QApplication a(argc, argv);
    a.setApplicationName("Proxmark3GUI");

    QIcon appIcon("/home/kali/.local/share/icons/hicolor/256x256/apps/proxmark3gui.png");
    if(appIcon.isNull()) {
        appIcon = QIcon::fromTheme("proxmark3gui");
    }
    if(!appIcon.isNull()) {
        a.setWindowIcon(appIcon);
    }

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
    QSettings* settings = new QSettings(iniPath, QSettings::IniFormat);
    settings->beginGroup("language");
    QString languageFile = settings->value("extPath").toString();
    QString languageName = settings->value("name").toString();
    settings->endGroup();
    settings->beginGroup("UI");
    QString theme = settings->value("Theme_Name").toString();
    settings->endGroup();
    if(languageName == "")
    {
        if(Util::chooseLanguage(settings))
        {
            settings->beginGroup("language");
            languageName = settings->value("name").toString();
            settings->endGroup();
        }
        else
            languageName = "en_US";
    }
    if(languageName == "(ext)")
    {
        settings->beginGroup("language");
        languageFile = settings->value("extPath").toString();
        settings->endGroup();
    }
    else
        languageFile = ":/i18n/" + languageName + ".qm";

    // Note that the translator must be created before the application's widgets.
    QTranslator* translator = new QTranslator();
    if(translator->load(languageFile))
        a.installTranslator(translator);
    else
        QMessageBox::information(nullptr, "Error", "Can't load " + languageFile + " as translation file.");

    QFile* themeFile = new QFile();
    QTextStream* themeStream = new QTextStream();
    QString qssString = a.styleSheet(); // default behavior
    if(theme == "(none)")
        ;
    else if(theme == "qdss_dark")
    {
        themeFile->setFileName(":/qdarkstyle/dark/darkstyle.qss");
        themeFile->open(QFile::ReadOnly | QFile::Text);
        themeStream->setDevice(themeFile);
        qssString = themeStream->readAll();
    }
    else if(theme == "qdss_light")
    {
        themeFile->setFileName(":/qdarkstyle/light/lightstyle.qss");
        themeFile->open(QFile::ReadOnly | QFile::Text);
        themeStream->setDevice(themeFile);
        qssString = themeStream->readAll();
    }
    else
    {
        qssString = MainWindow::getModernDarkStyle();
    }
    a.setStyleSheet(qssString);
    delete themeFile;
    delete themeStream;
    themeFile = nullptr;
    themeStream = nullptr;

    delete settings;
    settings = nullptr;

    MainWindow w;
    w.initUI();
    w.show();

    for(int i = 1; i < argc; ++i) {
        if(QString(argv[i]) == "--screenshot" && i + 1 < argc) {
            QString outPath = argv[i + 1];
            int tab = (i + 2 < argc) ? QString(argv[i + 2]).toInt() : 0;
            QTimer::singleShot(400, [&w, outPath, tab]() {
                if(tab > 0) {
                    QTabWidget* tw = w.findChild<QTabWidget*>("funcTab");
                    if(tw) tw->setCurrentIndex(tab);
                }
                QPixmap pix = w.grab();
                pix.save(outPath);
                qApp->quit();
            });
            break;
        }
    }

    return a.exec();
}


