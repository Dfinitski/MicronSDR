/*
 * This file is part of MicronSDR, a modified version of ExpertSDR
 *
 * MicronSDR is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 *
 * Options -> Firmware: the Micron-TRX bootloader (port of SDR-Micron_Bootloader.pyw, the same
 * protocol, steps, timeouts, retries and messages):
 *  - Search: lists the FTDI devices, opens "SDR-Micron" in the synchronous FIFO mode and enters
 *    the FPGA bootloader (SBL);
 *  - Write FW: Micron*.rbf -> FPGA configuration flash (ERS per 64 KB sector, WPD per 256-byte
 *    page, 2 attempts of the whole procedure, 3 retries of a page without an answer);
 *    Micron_MCU_fw*.hex -> PIC working firmware through the FPGA loader bridge (PWR / PRD:
 *    INFO, INVALIDATE, rows of 32 words, FINISH with CRC-16 and the version);
 *  - Restart (enabled after a successful write): the device restarts with the new firmware (RFW),
 *    the FIFO mode is reset and the device closed. Start in the main window releases the device
 *    the same way (RFW only after a successful write).
 * The device is used by the receiver too: before Search the main window stops it and closes
 * the USB connection (releaseDevice); Start takes the device back (shutdown).
 */

#ifndef FWLOADER_H
#define FWLOADER_H

#include <QWidget>
#include <QLibrary>
#include <QByteArray>
#include <QMap>
#include <QVector>
#include <QElapsedTimer>
#include <functional>

class QLabel;
class QLineEdit;
class QPushButton;

class FwLoader : public QWidget
{
    Q_OBJECT

public:
    explicit FwLoader(QWidget *parent = 0);
    ~FwLoader();

    bool isBusy() const { return busy; }        // erase / write in progress
    bool hasDevice() const { return usb != 0; }
    // the program closes: as Quit (RFW after a successful write), without the busy check
    void shutdown();
    // Logo: a packet over the open connection of the receiver (true: sent); without it the
    // loader opens the device itself, as logo_test.py
    void setPacketSender(std::function<bool(const QByteArray &)> f) { packetSender = f; }

signals:
    void releaseDevice();                       // before Search: the receiver must free the USB
    void deviceHeld(bool held);                 // the loader has / has released the device

private slots:
    void onSearch();
    void onBrowse();
    void onWrite();
    void onRestart();
    void onLogo();

private:
    // ---- FTDI D2XX (loaded at run time, as MicronTrx) ----
    typedef void   *FT_HANDLE;
    typedef quint32 FT_STATUS;
#if defined(Q_OS_WIN) && !defined(Q_OS_WIN64)
#define FWL_FTCALL __stdcall
#else
#define FWL_FTCALL
#endif
    typedef FT_STATUS (FWL_FTCALL *tCreateDeviceInfoList)(quint32 *);
    typedef FT_STATUS (FWL_FTCALL *tGetDeviceInfoDetail)(quint32, quint32 *, quint32 *, quint32 *, quint32 *,
                                                         void *, void *, FT_HANDLE *);
    typedef FT_STATUS (FWL_FTCALL *tOpenEx)(void *, quint32, FT_HANDLE *);
    typedef FT_STATUS (FWL_FTCALL *tClose)(FT_HANDLE);
    typedef FT_STATUS (FWL_FTCALL *tRead)(FT_HANDLE, void *, quint32, quint32 *);
    typedef FT_STATUS (FWL_FTCALL *tWrite)(FT_HANDLE, void *, quint32, quint32 *);
    typedef FT_STATUS (FWL_FTCALL *tSetBitMode)(FT_HANDLE, unsigned char, unsigned char);
    typedef FT_STATUS (FWL_FTCALL *tSetTimeouts)(FT_HANDLE, quint32, quint32);
    typedef FT_STATUS (FWL_FTCALL *tSetLatencyTimer)(FT_HANDLE, unsigned char);
    typedef FT_STATUS (FWL_FTCALL *tSetUSBParameters)(FT_HANDLE, quint32, quint32);
    typedef FT_STATUS (FWL_FTCALL *tGetQueueStatus)(FT_HANDLE, quint32 *);

    QLibrary ftLib;
    tCreateDeviceInfoList ftCreateDeviceInfoList;
    tGetDeviceInfoDetail  ftGetDeviceInfoDetail;
    tOpenEx               ftOpenEx;
    tClose                ftClose;
    tRead                 ftRead;
    tWrite                ftWrite;
    tSetBitMode           ftSetBitMode;
    tSetTimeouts          ftSetTimeouts;
    tSetLatencyTimer      ftSetLatencyTimer;
    tSetUSBParameters     ftSetUSBParameters;
    tGetQueueStatus       ftGetQueueStatus;
    bool loadD2xx();

    FT_HANDLE usb;          // device opened (uf / usb of the script)
    bool fl;                // firmware written successfully
    bool busy;              // erase / write in progress

    // ---- USB helpers (throw UsbError, as the exceptions of ftd2xx in the script) ----
    struct UsbError {};
    quint32 queueStatus();
    QByteArray usbRead(int n);
    void usbWrite(const QByteArray &d);
    void usbFlush();
    bool waitReply(int n, double timeout);
    enum Result { TR_OK, TR_TIMEOUT, TR_BAD };
    Result transact(const QByteArray &message, const QByteArray &expect, double timeout);
    void deviceResetAndClose();
    static QByteArray packet(const char *cmd, const QByteArray &rest = QByteArray());
    void sleepMs(int ms);               // keeps the window alive
    void update();                      // root.update()

    // ---- FPGA flash ----
    QString eraseAndWrite(const QByteArray &rbf, int pages, int sectors);
    void writeRbf(const QString &path);

    // ---- PIC (MCU) ----
    typedef QMap<int, int> HexMem;
    static bool mcuReadHex(const QString &name, HexMem &mem, QString *err);
    static int mcuCrc16(int crc, int b);
    static QString mcuPrepare(const HexMem &mem, QVector<int> &words);
    static QString mcuVersion(const QString &fname);
    bool readPacket32(double timeout, QByteArray &r);
    bool mcuRequest(const QByteArray &data, double timeout, QByteArray &d);
    QString mcuWrite(const QVector<int> &words, const QString &ver);
    void writeMcu(const QString &path, const QString &fname);

    void setButtons(bool enabled);

    QLabel *midleMsg;                   // device list / progress / result
    QLineEdit *logoEnter;               // Logo: up to 6 characters A-Z, 0-9
    QPushButton *logoBtn;
    QLabel *logoMsg;
    std::function<bool(const QByteArray &)> packetSender;
    QLineEdit *fileEnter;
    QPushButton *searchBtn, *browseBtn, *writeBtn, *restartBtn;
};

#endif // FWLOADER_H
