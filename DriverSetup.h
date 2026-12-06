/*
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 *
 * DriverSetup - the USB driver of the Micron-TRX / SDR-Micron (FTDI D2XX) installed from the
 * program (v326). Start finds no driver (no ftd2xx.dll, or an FTDI device, USB VID 0403, plugged
 * in with no driver installed): the program offers to install it and runs the driver installer
 * of FTDI with the administrator rights (Windows asks the user). The installer is looked up next
 * to the program, in the folder "drivers":
 *   - CDM*.exe (the setup of FTDI, CDM212364_Setup.exe ...): run as it is;
 *   - else ftdibus.inf (the unpacked driver of FTDI): pnputil /add-driver ftdibus.inf /install.
 * No installer there: the download page of FTDI is offered.
 */
#ifndef DRIVERSETUP_H
#define DRIVERSETUP_H

#include <QString>

class QWidget;

namespace DriverSetup
{
    // an FTDI device (USB VID 0403) plugged in, its driver not installed (name: its description)
    bool ftdiWithoutDriver(QString *name = nullptr);
    // the question to the user and the installer started; why: the error of the start
    void offer(QWidget *parent, const QString &why);
}

#endif
