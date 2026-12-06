#include "micronsdr.h"
#include <QtGlobal>
#include <QApplication>
#include "Theme.h"
#include "Frameless.h"
#include <QFont>
#include <QTranslator>
#include "Logger/VLogger.h"
#include <QMutex>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDebug>

#include "HeapCheck.h"
#include "ConfigFile.h"
#include <QThread>     // crash report into the log (installCrashReporter)
#include <QSettings>
#include <QStandardPaths>
#include <QLockFile>
#include <QSysInfo>
#include <QScreen>
#include <QTimer>
#include <QElapsedTimer>
#include <atomic>
#include <thread>
#include <chrono>

// The watchdog (v322): the main thread marks a time every 200 ms; another thread writes into the
// log when the mark is older than 1.5 s (the window does not answer: where and for how long)
static std::atomic<qint64> g_beatMs(0);
static QElapsedTimer g_clock;
static void startWatchdog(QApplication *a)
{
    g_clock.start();
    g_beatMs.store(0);
    QTimer *beat = new QTimer(a);
    QObject::connect(beat, &QTimer::timeout, [] { g_beatMs.store(g_clock.elapsed()); });
    beat->start(200);
    std::thread([] {
        bool stalled = false;
        qint64 since = 0;
        for(;;)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            const qint64 now = g_clock.elapsed(), last = g_beatMs.load();
            if(!stalled && now - last > 1500)
            {
                stalled = true;
                since = last;
                qWarning("watchdog: the main thread does not answer for %lld ms (since %lld ms after the start)",
                         (long long)(now - last), (long long)last);
            }
            else if(stalled && now - last <= 1500)
            {
                stalled = false;
                qWarning("watchdog: the main thread answers again, it stood %lld ms", (long long)(last - since));
            }
        }
    }).detach();
}

// MicronSDR: all qDebug / qWarning output to My Documents/Micronsdr_log/micron_log.txt (v323; was
// %USERPROFILE%/MicronSDR/micron_log.txt), appended, for finding problems on the user's machine
static QFile *g_logFile = 0;
static QMutex g_logMutex;
// The settings folder was ~/ExpertSDR before the program got its own name: copied once to
// ~/MicronSDR at the first start (the old folder stays as it is, for an older build)
static bool copyTree(const QString &from, const QString &to)
{
    QDir src(from);
    if(!QDir().mkpath(to))
        return false;
    bool ok = true;
    for(const QFileInfo &fi : src.entryInfoList(QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot))
    {
        const QString dst = to + "/" + fi.fileName();
        // v327: ExpertSDR.ini is the file of the old program, MicronSDR neither reads nor writes it
        if(fi.isFile() && fi.fileName().compare(QLatin1String("ExpertSDR.ini"), Qt::CaseInsensitive) == 0)
            continue;
        if(fi.isDir())
            ok = copyTree(fi.absoluteFilePath(), dst) && ok;
        else if(!QFile::exists(dst))
            ok = QFile::copy(fi.absoluteFilePath(), dst) && ok;
    }
    return ok;
}

static QString migrateSettings()
{
    const QString oldDir = QDir::homePath() + "/ExpertSDR", newDir = QDir::homePath() + "/MicronSDR";
    if(QDir(newDir).exists() || !QDir(oldDir).exists())
        return QString();
    const bool ok = copyTree(oldDir, newDir);
    return QString("settings: %1 copied to %2%3").arg(oldDir, newDir, ok ? QString() : QString(" (some files failed)"));
}

static void micronLogHandler(QtMsgType type, const QMessageLogContext &, const QString &msg)
{
    QMutexLocker lock(&g_logMutex);
    if(!g_logFile)
        return;
    const char *t = (type == QtWarningMsg) ? "W " : (type == QtCriticalMsg || type == QtFatalMsg) ? "E " : "  ";
    QByteArray line = QTime::currentTime().toString("hh:mm:ss.zzz ").toLatin1() + t + msg.toLocal8Bit() + "\r\n";
    // at the end of the file as it is now (v324): two copies of the program (one still closing, the
    // next one started) wrote over each other's lines from their own positions
    g_logFile->seek(g_logFile->size());
    g_logFile->write(line);
    g_logFile->flush();
}

int main(int argc, char *argv[])
{
    // Options -> Load restarts the program with "--wait 3000": the old copy has to close (the device, the files) first
    for(int i = 1; i + 1 < argc; i++)
        if(QByteArray(argv[i]) == "--wait")
            QThread::msleep(qBound(0, QByteArray(argv[i + 1]).toInt(), 10000));
    // Direct3D swap chain of Qt (the D3D11 / D3D12 backends of the RHI) without the flip model:
    // the classic blit swap chain. Set here, always, before QApplication: Qt reads it when the
    // first window gets its swap chain, and a value from the user's environment is overridden.
    qputenv("QT_D3D_NO_FLIP", "1");
    // Qt 6 scales the interface by the Windows display scale (125 %, 150 %, ...): the panorama
    // draws its lines and texts for the screen pixels (rgl, PanFont), the waterfall one row per
    // screen pixel. MICRON_HIGHDPI=0 in the environment: no scaling (pixels as Qt 5 drew them)
    if(qEnvironmentVariable("MICRON_HIGHDPI") == QLatin1String("0"))
        qputenv("QT_ENABLE_HIGHDPI_SCALING", "0");
    else
        QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication a(argc, argv);
    const QString migrated = migrateSettings();
    QDir().mkpath(QDir::homePath() + "/MicronSDR");
    // the log: in My Documents, its own folder Micronsdr_log (v323), easy to find and to copy
    const QString logDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/Micronsdr_log";
    QDir().mkpath(logDir);
    g_logFile = new QFile(logDir + "/micron_log.txt");
    // appended (several starts in one file), a new file when it is over 2 MB
    if(g_logFile->exists() && g_logFile->size() > 2*1024*1024)
        g_logFile->remove();
    if(g_logFile->open(QIODevice::WriteOnly | QIODevice::Append))
    {
        g_logFile->write("\r\n===== start " + QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss").toLatin1() + " =====\r\n");
        qInstallMessageHandler(micronLogHandler);
    }
    else
    {
        delete g_logFile;
        g_logFile = 0;
    }
    // a crash writes the call stack into the same log (HeapCheck.cpp)
    installCrashReporter(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(logDir + "/micron_log.txt").utf16()));
    // the machine (v322: what the log is from)
    qInfo().noquote() << "system:" << QSysInfo::prettyProductName() << "kernel" << QSysInfo::kernelVersion()
                      << QSysInfo::currentCpuArchitecture() << "cpus" << QThread::idealThreadCount()
                      << "Qt" << qVersion();
    if(QScreen *sc = QGuiApplication::primaryScreen())
        qInfo().noquote() << "screen:" << sc->size().width() << "x" << sc->size().height() << "dpr" << sc->devicePixelRatio()
                          << "logical dpi" << sc->logicalDotsPerInch();
    startWatchdog(&a);
    // another copy still running (v324): it may hold the device and the sound card - into the log
    static QLockFile *instanceLock = new QLockFile(logDir + "/micronsdr.lock");
    instanceLock->setStaleLockTime(0);
    if(!instanceLock->tryLock(100))
    {
        qint64 pid = 0;
        QString host, app;
        instanceLock->getLockInfo(&pid, &host, &app);
        qWarning("start: another copy of the program is running (pid %lld): the device and the sound may be busy",
                 (long long)pid);
    }
    // v330: the lock file removed when the program ends (it stayed: the lock was never released)
    QObject::connect(&a, &QCoreApplication::aboutToQuit, [] { instanceLock->unlock(); });
    // MicronSDR: the settings (see ConfigFile.h).
    //  - Options -> Load / Default: the chosen file (put into pending_load.cfg) is set now, before anything reads the settings;
    //  - the first start (no ~/MicronSDR/Options.ini): the defaults from Config_1.cfg next to the program;
    //  - then the program works with ~/MicronSDR/*.ini; Config_1.cfg is changed only by Options -> Save As into it
    //    (it is made once from the current settings when there is none).
    //  - v395: a Config_1.cfg next to the program that this computer does not know (brought from
    //    another computer, put there by hand) is offered, once
    //  - v404: the first two before the look below: it writes its keys into Options.ini, and so on a
    //    new computer Options.ini was there already, Config_1.cfg was never loaded and the program
    //    started with the built-in defaults (the green waterfall)
    bool settingsSet = false;
    if(ConfigFile::applyPending())
    {
        qDebug() << "qApp: the loaded settings are in place";
        settingsSet = true;
    }
    else if(!QFile::exists(ConfigFile::settingsDir() + "/Options.ini"))
    {
        if(QFile::exists(ConfigFile::defaultPath()))
        {
            ConfigFile::importFrom(ConfigFile::defaultPath());
            ConfigFile::rememberDefault();
        }
        else
            qDebug() << "qApp: the first start, no Config_1.cfg - the built-in defaults";
        settingsSet = true;
    }
    // The look (v322: switches for a machine where it gets in the way; Options.ini, [Look]):
    //   AppStyle=false  - no style sheet of the program (styles/controls.qss, menu.qss);
    //   Frameless=false - the windows keep the system title bar (Frameless.cpp).
    // The keys are written with their values at every start, to be found and changed.
    {
        QSettings look(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
        const bool appStyle = look.value("Look/AppStyle", true).toBool();
        const bool frameless = look.value("Look/Frameless", true).toBool();
        look.setValue("Look/AppStyle", appStyle);
        look.setValue("Look/Frameless", frameless);
        // the look of the whole program (v310): the controls of every window and the menus in the
        // theme (styles/controls.qss, styles/menu.qss, themes/deep_ocean.json); a window's own
        // style sheet wins
        if(appStyle)
            a.setStyleSheet(Theme::styleSheet(":/styles/controls.qss") + Theme::styleSheet(":/styles/menu.qss"));
        // the windows without the system title bar: message boxes, dialogs, tool windows (v316)
        if(frameless)
            Frameless::install(&a);
        qInfo() << "look: AppStyle" << appStyle << "Frameless" << frameless;
    }
    if(!migrated.isEmpty())
        qDebug().noquote() << migrated;

    // the settings, continued (v404: the pending file and the first start are set above, before the look)
    if(settingsSet)
        qDebug() << "qApp: the settings are set (the first start or a loaded file)";
    else if(ConfigFile::defaultIsNew())
    {
        const QString def = QDir::toNativeSeparators(ConfigFile::defaultPath());
        const QString saved = ConfigFile::savedTime(ConfigFile::defaultPath());
        const bool load = QMessageBox::question(nullptr, "MicronSDR",
            QString("Next to the program there is\n%1%2\n\nIts settings differ from the settings of this computer "
                    "(%3).\n\nLoad the settings of Config_1.cfg?\n\nYes: they replace the settings of this computer.\n"
                    "No: the settings of this computer stay (this file is not offered again).")
                .arg(def, saved.isEmpty() ? QString() : "\n(saved " + saved + ")",
                     QDir::toNativeSeparators(ConfigFile::settingsDir())),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes;
        if(load)
        {
            QString why;
            if(ConfigFile::importFrom(ConfigFile::defaultPath(), &why))
                qDebug().noquote() << "qApp: the settings of" << def << "loaded (a new Config_1.cfg)";
            else
                qWarning().noquote() << "qApp: can't load" << def << why;
        }
        else
            qDebug().noquote() << "qApp: a new" << def << "not loaded (the operator)";
        ConfigFile::rememberDefault();
    }
    else if(!QFile::exists(ConfigFile::defaultPath()))
        ConfigFile::exportTo(ConfigFile::defaultPath());


    // the icon of the windows: the MicronSDR logo (PNG in the resources, every size the
    // window title, the taskbar and Alt+Tab ask for; MainIcon.ico is the one of the .exe)
    QIcon icon;
    for(int sz : { 16, 32, 48, 256 })
        icon.addFile(QString(":images/micron_icon_%1.png").arg(sz), QSize(sz, sz));
    a.setWindowIcon(icon);

//I set font for qt5
//For qt4 can be set at ~/.config/Trolletch.conf and add nex three lines
//[Qt]
//style=Fusion or Windows or GTK+
//font="Times New Roman,9,-1,5,50,0,0,0,0,0"

    QFile res(":images/font/Times_New_Roman.ttf");
    if(!res.open(QIODevice::ReadOnly))
    {
        qDebug()<<"not able to open font";
    }
    QFont myfont;
    // MicronSDR: Tahoma 8 (the classic Windows dialog font, as in the newer ExpertSDR) instead of
    // Times New Roman - a sans-serif font reads clearly on the dark background
    myfont.setFamily("Tahoma");
    myfont.setPointSize(8);
    a.setFont(myfont);


    QTranslator translator(0);
        if(translator.load( QString("MicronSDR_ru"), "." ))
            a.installTranslator(&translator);
        else
            qWarning() << "qApp: set translation file - file is not exist!";



    int ret;
    {
        MicronSDR w;
        w.show();
        ret = a.exec();
    }
    return ret;
}
