// All the settings in one file: see ConfigFile.h
#include "ConfigFile.h"
#include <QSettings>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCoreApplication>
#include <QDateTime>
#include <QStringList>
#include <QDebug>
#include <QCryptographicHash>

static const char *FORMAT = "MicronSDR-Config-1";

QString ConfigFile::settingsDir()
{
    return QDir::homePath() + "/MicronSDR";
}

QString ConfigFile::defaultPath()
{
    return QCoreApplication::applicationDirPath() + "/Config_1.cfg";
}

QString ConfigFile::pendingPath()
{
    return settingsDir() + "/pending_load.cfg";
}

static QString optionsIni() { return ConfigFile::settingsDir() + "/Options.ini"; }
static QString defaultSig() { return ConfigFile::settingsDir() + "/Config_1.sig"; }

// v395: the content of a file (SHA-1, hex); empty when it can't be read
static QByteArray fileHash(const QString &file)
{
    QFile f(file);
    if(!f.open(QIODevice::ReadOnly))
        return QByteArray();
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData(&f);
    return h.result().toHex();
}

void ConfigFile::rememberDefault()
{
    const QByteArray h = fileHash(defaultPath());
    if(h.isEmpty())
        return;
    QDir().mkpath(settingsDir());
    QFile f(defaultSig());
    if(f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(h + "\n");
}

bool ConfigFile::defaultIsNew()
{
    const QString def = defaultPath();
    if(!QFile::exists(def) || !QFile::exists(optionsIni()))
        return false;
    const QByteArray h = fileHash(def);
    QFile f(defaultSig());
    if(f.open(QIODevice::ReadOnly))
        return !h.isEmpty() && f.readLine().trimmed() != h;
    // nothing remembered yet (the first start of v395): new only when it is newer than the
    // settings of this computer (they are written at every exit)
    if(QFileInfo(def).lastModified() > QFileInfo(optionsIni()).lastModified())
        return true;
    rememberDefault();
    return false;
}

QString ConfigFile::savedTime(const QString &file)
{
    QSettings in(file, QSettings::IniFormat);
    return in.value("Info/Saved").toString();
}
static QString sunSdrIni() { return ConfigFile::settingsDir() + "/SunSDR.ini"; }
static QString psDir() { return ConfigFile::settingsDir() + "/PureSignal"; }

// every key of src into dst under the group prefix
static int copyKeys(QSettings &src, QSettings &dst, const QString &prefix)
{
    const QStringList keys = src.allKeys();
    for(const QString &k : keys)
        dst.setValue(prefix + "/" + k, src.value(k));
    return keys.size();
}

bool ConfigFile::exportTo(const QString &file, QString *why)
{
    QFile::remove(file);
    QSettings out(file, QSettings::IniFormat);
    out.clear();
    out.setValue("Info/Format", FORMAT);
    out.setValue("Info/Saved", QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss"));
    out.setValue("Info/Program", QCoreApplication::applicationFilePath());
    int n = 0;
    {
        QSettings o(optionsIni(), QSettings::IniFormat);
        n += copyKeys(o, out, "Options");
    }
    {
        QSettings c(sunSdrIni(), QSettings::IniFormat);
        n += copyKeys(c, out, "Calibration");
    }
    // the PureSignal corrections of the bands
    const QStringList ps = QDir(psDir()).entryList(QStringList() << "*.ps", QDir::Files);
    for(const QString &f : ps)
    {
        QFile in(psDir() + "/" + f);
        if(in.open(QIODevice::ReadOnly))
            out.setValue("PureSignal/" + QString(f).replace('.', '_'), QString::fromLatin1(in.readAll().toBase64()));
    }
    out.setValue("PureSignal/files", ps);
    out.sync();
    if(out.status() != QSettings::NoError)
    {
        if(why)
            *why = "can't write " + file;
        qWarning() << "Config: can't write" << file;
        return false;
    }
    qDebug().noquote() << QString("Config: %1 settings and %2 PureSignal files saved to %3").arg(n).arg(ps.size()).arg(file);
    if(QFileInfo(file) == QFileInfo(defaultPath()))
        rememberDefault();          // v395: our own Config_1.cfg is not offered at the start
    return true;
}

static bool isOldOptions(const QString &file)
{
    QFile f(file);
    if(!f.open(QIODevice::ReadOnly))
        return false;
    return QString::fromLatin1(f.readLine(64)).trimmed() == "[MainWindow]";
}

bool ConfigFile::check(const QString &file, QString *why)
{
    if(!QFileInfo(file).isFile())
    {
        if(why)
            *why = "no file " + file;
        return false;
    }
    if(isOldOptions(file))
        return true;
    QSettings in(file, QSettings::IniFormat);
    if(in.value("Info/Format").toString() != FORMAT)
    {
        if(why)
            *why = "not a MicronSDR settings file";
        return false;
    }
    return true;
}

bool ConfigFile::importFrom(const QString &file, QString *why)
{
    if(!check(file, why))
        return false;
    if(isOldOptions(file))
    {
        // an old Options.ini: only the options
        QFile::remove(optionsIni());
        if(!QFile::copy(file, optionsIni()))
        {
            if(why)
                *why = "can't write " + optionsIni();
            return false;
        }
        qDebug().noquote() << "Config: Options.ini loaded from" << file;
        return true;
    }
    QSettings in(file, QSettings::IniFormat);
    QDir().mkpath(settingsDir());
    int n = 0;
    {
        QFile::remove(optionsIni());
        QSettings o(optionsIni(), QSettings::IniFormat);
        in.beginGroup("Options");
        const QStringList keys = in.allKeys();
        for(const QString &k : keys)
            o.setValue(k, in.value(k));
        in.endGroup();
        o.sync();
        n += keys.size();
    }
    {
        QFile::remove(sunSdrIni());
        QSettings c(sunSdrIni(), QSettings::IniFormat);
        in.beginGroup("Calibration");
        const QStringList keys = in.allKeys();
        for(const QString &k : keys)
            c.setValue(k, in.value(k));
        in.endGroup();
        c.sync();
        n += keys.size();
    }
    const QStringList ps = in.value("PureSignal/files").toStringList();
    // the PureSignal corrections exactly as in the file (the old ones of other bands removed)
    const QStringList oldPs = QDir(psDir()).entryList(QStringList() << "*.ps", QDir::Files);
    for(const QString &f : oldPs)
        QFile::remove(psDir() + "/" + f);
    if(!ps.isEmpty())
    {
        QDir().mkpath(psDir());
        for(const QString &f : ps)
        {
            QFile out(psDir() + "/" + f);
            if(out.open(QIODevice::WriteOnly | QIODevice::Truncate))
                out.write(QByteArray::fromBase64(in.value("PureSignal/" + QString(f).replace('.', '_')).toString().toLatin1()));
        }
    }
    qDebug().noquote() << QString("Config: %1 settings and %2 PureSignal files loaded from %3 (saved %4)")
                          .arg(n).arg(ps.size()).arg(file).arg(in.value("Info/Saved").toString());
    return true;
}

static const char *BUILTIN = "MicronSDR-Builtin-Defaults";

bool ConfigFile::requestBuiltinDefaults()
{
    QFile::remove(pendingPath());
    QSettings p(pendingPath(), QSettings::IniFormat);
    p.setValue("Info/Format", BUILTIN);
    p.sync();
    return p.status() == QSettings::NoError;
}

bool ConfigFile::applyPending()
{
    const QString p = pendingPath();
    if(!QFile::exists(p))
        return false;
    {
        QSettings in(p, QSettings::IniFormat);
        if(in.value("Info/Format").toString() == BUILTIN)
        {
            // the built-in defaults of the options (the calibration is kept)
            QFile::remove(optionsIni());
            qDebug() << "Config: Options.ini removed - the built-in defaults";
            QFile::remove(p);
            return true;
        }
    }
    QString why;
    if(!importFrom(p, &why))
        qWarning().noquote() << "Config: the pending load failed:" << why;
    QFile::remove(p);
    return true;
}
