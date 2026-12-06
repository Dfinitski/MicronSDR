/*
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 *
 * DriverSetup - the USB driver (FTDI D2XX) installed from the program (v326); see DriverSetup.h.
 */
#include "DriverSetup.h"
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QPushButton>
#include <QDesktopServices>
#include <QUrl>
#include <QTimer>
#include <QDebug>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <setupapi.h>
#include <shellapi.h>
#endif

namespace {

const char *kFtdiPage = "https://ftdichip.com/drivers/d2xx-drivers/";

// the installer next to the program: <program>/drivers/CDM*.exe, else <program>/drivers/.../ftdibus.inf
QString findInstaller(bool *isInf)
{
    *isInf = false;
    QDir d(QCoreApplication::applicationDirPath() + "/drivers");
    if(!d.exists())
        return QString();
    const QStringList exe = d.entryList(QStringList() << "CDM*.exe", QDir::Files, QDir::Name | QDir::Reversed);
    if(!exe.isEmpty())
        return d.absoluteFilePath(exe.first());          // the newest name first
    if(d.exists("ftdibus.inf"))
    {
        *isInf = true;
        return d.absoluteFilePath("ftdibus.inf");
    }
    for(const QString &sub : d.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if(QFileInfo::exists(d.absoluteFilePath(sub + "/ftdibus.inf")))
        {
            *isInf = true;
            return d.absoluteFilePath(sub + "/ftdibus.inf");
        }
    return QString();
}

#ifdef Q_OS_WIN
// the installer started with the administrator rights (Windows asks); its process handle or null
HANDLE runElevated(const QString &file, const QString &args)
{
    const std::wstring f = QDir::toNativeSeparators(file).toStdWString();
    const std::wstring a = args.toStdWString();
    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = f.c_str();
    sei.lpParameters = a.empty() ? nullptr : a.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if(!ShellExecuteExW(&sei))
    {
        qWarning("driver: the installer not started, error %lu", (unsigned long)GetLastError());
        return nullptr;
    }
    return sei.hProcess;
}
#endif

} // namespace

bool DriverSetup::ftdiWithoutDriver(QString *name)
{
#ifdef Q_OS_WIN
    HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if(set == INVALID_HANDLE_VALUE)
        return false;
    bool found = false;
    SP_DEVINFO_DATA dev = {};
    dev.cbSize = sizeof(dev);
    for(DWORD i = 0; !found && SetupDiEnumDeviceInfo(set, i, &dev); i++)
    {
        wchar_t buf[1024];
        if(!SetupDiGetDeviceRegistryPropertyW(set, &dev, SPDRP_HARDWAREID, nullptr, (PBYTE)buf, sizeof(buf) - 4, nullptr))
            continue;
        buf[1023] = 0;
        if(!QString::fromWCharArray(buf).contains("VID_0403", Qt::CaseInsensitive))
            continue;
        // the driver key: there when a driver is installed for the device
        wchar_t drv[256];
        if(SetupDiGetDeviceRegistryPropertyW(set, &dev, SPDRP_DRIVER, nullptr, (PBYTE)drv, sizeof(drv) - 4, nullptr))
            continue;
        found = true;
        wchar_t desc[256] = {};
        SetupDiGetDeviceRegistryPropertyW(set, &dev, SPDRP_DEVICEDESC, nullptr, (PBYTE)desc, sizeof(desc) - 4, nullptr);
        desc[255] = 0;
        if(name)
            *name = QString::fromWCharArray(desc);
        qInfo().noquote() << "driver: an FTDI device with no driver:" << QString::fromWCharArray(desc) << QString::fromWCharArray(buf);
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
#else
    Q_UNUSED(name);
    return false;
#endif
}

void DriverSetup::offer(QWidget *parent, const QString &why)
{
    bool isInf = false;
    const QString inst = findInstaller(&isInf);
    qInfo().noquote() << "driver: offered (" + why + "), installer:" << (inst.isEmpty() ? QString("none") : inst);
    QMessageBox box(QMessageBox::Warning, "Micron-TRX", why, QMessageBox::NoButton, parent);
    QPushButton *go = nullptr;
    if(!inst.isEmpty())
    {
        box.setInformativeText(QObject::tr("The USB driver of the device (FTDI D2XX) is not installed.\n"
                                           "Install it now? Windows asks for the administrator rights."));
        go = box.addButton(QObject::tr("Install the driver"), QMessageBox::AcceptRole);
    }
    else
    {
        box.setInformativeText(QObject::tr("The USB driver of the device (FTDI D2XX) is not installed, and there is "
                                           "no driver installer in the folder \"drivers\" of the program.\n"
                                           "Download the D2XX driver of FTDI (the setup executable) and install it."));
        go = box.addButton(QObject::tr("Open the FTDI page"), QMessageBox::AcceptRole);
    }
    box.addButton(QMessageBox::Close);
    box.exec();
    if(box.clickedButton() != go)
        return;
    if(inst.isEmpty())
    {
        QDesktopServices::openUrl(QUrl(kFtdiPage));
        return;
    }
#ifdef Q_OS_WIN
    HANDLE h = isInf ? runElevated("pnputil.exe", "/add-driver \"" + QDir::toNativeSeparators(inst) + "\" /install")
                     : runElevated(inst, QString());
    if(!h)
    {
        QMessageBox::warning(parent, "Micron-TRX", QObject::tr("The driver installer was not started (no administrator "
                                                               "rights given?).\n%1").arg(QDir::toNativeSeparators(inst)));
        return;
    }
    qInfo().noquote() << "driver: installer started:" << inst;
    // its end: polled, the program keeps working
    QTimer *t = new QTimer(qApp);
    QObject::connect(t, &QTimer::timeout, t, [t, h, isInf]() {
        if(WaitForSingleObject(h, 0) != WAIT_OBJECT_0)
            return;
        t->stop();
        t->deleteLater();
        DWORD code = 0;
        GetExitCodeProcess(h, &code);
        CloseHandle(h);
        qInfo("driver: installer finished, exit code %lu", (unsigned long)code);
        // pnputil: 0 done, 3010 done with a restart wanted; the setup of FTDI has its own window
        QString text = QObject::tr("The driver installer has finished.\nUnplug the device, plug it in again and press Start.");
        if(isInf && code != 0 && code != 3010)
            text = QObject::tr("The driver was not installed (pnputil, code %1).").arg(code);
        else if(isInf && code == 3010)
            text += QObject::tr("\nWindows asks for a restart.");
        QMessageBox::information(nullptr, "Micron-TRX", text);
    });
    t->start(500);
#endif
}
