// Options -> Firmware: the Micron-TRX bootloader, see FwLoader.h
// A port of SDR-Micron_Bootloader.pyw (Python 2 / Tkinter / ftd2xx): the same steps and texts.

#include "FwLoader.h"
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QGroupBox>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QFileDialog>
#include <QFileInfo>
#include <QFile>
#include <QDir>
#include <QTextStream>
#include <QCoreApplication>
#include <QThread>
#include <QDebug>
#include <QStandardPaths>

// ------------------------------------------------------------------
//    Protocol / device constants (as in the script)
// ------------------------------------------------------------------
static const int    REPLY_LEN      = 32;            // every answer of the loader is 32 bytes
static const int    PAGE_SIZE      = 256;
static const int    SECTOR_PAGES   = 256;           // 64 KB sector = 256 pages
static const int    MAX_SECTORS    = 28;            // loader accepts sectors 0..27 (1.75 MB)
static const int    MAX_FW_SIZE    = MAX_SECTORS * SECTOR_PAGES * PAGE_SIZE;

static const double ERASE_TIMEOUT  = 6.0;           // s, EPCS16 sector erase: typ 0.7 s, max 3 s
static const double PAGE_TIMEOUT   = 1.0;           // s, page write + verify takes ~10 ms
static const double LATE_REPLY     = 1.0;           // s, extra wait for a late answer before a retry
static const int    PAGE_RETRIES   = 3;
static const int    WRITE_ATTEMPTS = 2;             // whole procedure (erase + write)

// PIC (MCU) loader, reached through the FPGA loader bridge (PWR / PRD)
static const char  *MCU_PREFIX      = "Micron_MCU_fw";  // file name prefix of the PIC working firmware (.hex)
static const int    MCU_APP_START   = 0x4000;       // working firmware area, words
static const int    MCU_APP_END     = 0x7FE0;       // passport row
static const int    MCU_ROW         = 32;           // words per row (block)
static const int    MCU_CFG         = 0x8000;       // configuration words: ignored
static const int    MCU_BLANK       = 0x3FFF;
static const double MCU_TIMEOUT     = 1.0;          // s, one request (57600 Bd, row write ~5 ms)
static const double MCU_CRC_TIMEOUT = 3.0;          // s, requests where the PIC reads the whole area
static const int    MCU_RETRIES     = 3;

static const quint32 FT_OK = 0;
static const quint32 FT_OPEN_BY_SERIAL_NUMBER = 1;

static QByteArray preamble()
{
    return QByteArray(7, (char)0x55) + QByteArray(1, (char)0xD5);
}

static const char *HINT_TEXT =
    "Make sure the device is in the bootloader mode\nand click the button for search FTDI devices.";

// ------------------------------------------------------------------
//    User Interface
// ------------------------------------------------------------------
// v394: where the FirmWare files are looked for at first: the desktop of the user
static QString desktopDir()
{
    const QString d = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    return QDir::toNativeSeparators(d.isEmpty() ? QDir::homePath() : d);
}

FwLoader::FwLoader(QWidget *parent)
    : QWidget(parent), usb(0), fl(false), busy(false), restartBtn(0), logoEnter(0), logoBtn(0), logoMsg(0)
{
    ftCreateDeviceInfoList = 0;
    ftGetDeviceInfoDetail = 0;
    ftOpenEx = 0; ftClose = 0; ftRead = 0; ftWrite = 0; ftSetBitMode = 0; ftSetTimeouts = 0;
    ftSetLatencyTimer = 0; ftSetUSBParameters = 0; ftGetQueueStatus = 0;

    // the style of the other Options pages: a group box, fixed places, plain widgets
    // 2/3 of the page: the loader, every line centred; the right third: Logo (to be made)
    QGroupBox *gb = new QGroupBox("Firmware", this);
    gb->setGeometry(5, 0, 390, 275);
    gb->setAlignment(Qt::AlignHCenter);
    QGroupBox *logo = new QGroupBox("Logo", this);
    logo->setGeometry(400, 0, 195, 275);
    logo->setAlignment(Qt::AlignHCenter);
    // Logo: the text of the start screen of the device (PIC packet, CMD 1, protocol 3.6):
    // up to 6 upper-case characters, no special characters or spaces
    QLabel *logoHint = new QLabel("Text on the display of the device:\nup to 6 characters, A-Z and 0-9", logo);
    logoHint->setGeometry(5, 18, 185, 30);
    logoHint->setAlignment(Qt::AlignCenter);
    logoEnter = new QLineEdit(logo);
    logoEnter->setGeometry(47, 56, 100, 21);
    logoEnter->setAlignment(Qt::AlignCenter);
    logoEnter->setMaxLength(6);
    logoEnter->setValidator(new QRegularExpressionValidator(QRegularExpression("[A-Za-z0-9]{0,6}"), logoEnter));
    // v392: the edit field of the theme (controls.qss of the whole program), no own colours
    logoEnter->setToolTip("Up to 6 characters: letters A-Z (made upper case) and digits, no spaces");
    connect(logoEnter, &QLineEdit::textEdited, this, [this](const QString &t) {
        if(t != t.toUpper())
        {
            int c = logoEnter->cursorPosition();
            logoEnter->setText(t.toUpper());
            logoEnter->setCursorPosition(c);
        }
        logoBtn->setEnabled(!t.isEmpty());
    });
    logoBtn = new QPushButton("Change logo", logo);
    logoBtn->setGeometry(52, 86, 91, 23);
    logoEnter->setText("MICRON");       // default text
    logoBtn->setEnabled(true);
    logoBtn->setToolTip("Writes the text into the device (stored there). The logo screen: button P1 on the microphone.");
    logoMsg = new QLabel(logo);
    logoMsg->setGeometry(5, 118, 185, 60);
    logoMsg->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    logoMsg->setWordWrap(true);
    connect(logoEnter, &QLineEdit::returnPressed, this, [this]() { if(logoBtn->isEnabled()) onLogo(); });
    connect(logoBtn, SIGNAL(clicked()), this, SLOT(onLogo()));
    QLabel *hint = new QLabel(QString::fromLatin1(HINT_TEXT), gb);
    hint->setGeometry(10, 18, 370, 30);
    hint->setAlignment(Qt::AlignCenter);
    hint->setWordWrap(true);
    searchBtn = new QPushButton("Search", gb);
    searchBtn->setGeometry(155, 52, 81, 23);
    searchBtn->setToolTip("Lists the FTDI devices and opens SDR-Micron in the bootloader (SBL).\n"
                          "The receiver is stopped and its USB connection closed first.");
    // what happens: the device list (up to 5 devices), erasing / writing, the result
    midleMsg = new QLabel("Device list", gb);
    midleMsg->setGeometry(10, 80, 370, 88);
    midleMsg->setFrameStyle(QFrame::StyledPanel | QFrame::Sunken);
    midleMsg->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    midleMsg->setWordWrap(true);
    midleMsg->setMargin(4);
    midleMsg->setTextInteractionFlags(Qt::TextSelectableByMouse);
    fileEnter = new QLineEdit(desktopDir(), gb);     // v394: the desktop (was the folder of the program)
    fileEnter->setGeometry(25, 176, 340, 21);
    fileEnter->setAlignment(Qt::AlignCenter);
    // v392: the edit field of the theme (controls.qss of the whole program), no own colours
    fileEnter->setToolTip("Micron*.rbf: FPGA FirmWare;  Micron_MCU_fw*.hex: MCU (PIC) FirmWare");
    browseBtn = new QPushButton("Browse", gb);
    browseBtn->setGeometry(110, 208, 81, 23);
    writeBtn = new QPushButton("Write FW", gb);
    writeBtn->setGeometry(199, 208, 81, 23);
    restartBtn = new QPushButton("Restart", gb);
    restartBtn->setGeometry(155, 242, 81, 23);
    restartBtn->setToolTip("After a successful writing: the device restarts with the new FirmWare (RFW)\n"
                           "and is released. Then press Start in the main window.");
    browseBtn->setEnabled(false);
    writeBtn->setEnabled(false);
    restartBtn->setEnabled(false);
    connect(fileEnter, &QLineEdit::textChanged, this, [this](const QString &t) {
        QString s = t.trimmed().toLower();
        writeBtn->setEnabled(usb && !busy && (s.endsWith(".rbf") || s.endsWith(".hex")));
    });

    connect(searchBtn, SIGNAL(clicked()), this, SLOT(onSearch()));
    connect(browseBtn, SIGNAL(clicked()), this, SLOT(onBrowse()));
    connect(writeBtn, SIGNAL(clicked()), this, SLOT(onWrite()));
    connect(restartBtn, SIGNAL(clicked()), this, SLOT(onRestart()));
}

FwLoader::~FwLoader()
{
    shutdown();
}

bool FwLoader::loadD2xx()
{
    if(ftLib.isLoaded())
        return true;
    ftLib.setFileName("ftd2xx");
    if(!ftLib.load())
        return false;
    ftCreateDeviceInfoList = (tCreateDeviceInfoList)ftLib.resolve("FT_CreateDeviceInfoList");
    ftGetDeviceInfoDetail  = (tGetDeviceInfoDetail) ftLib.resolve("FT_GetDeviceInfoDetail");
    ftOpenEx           = (tOpenEx)          ftLib.resolve("FT_OpenEx");
    ftClose            = (tClose)           ftLib.resolve("FT_Close");
    ftRead             = (tRead)            ftLib.resolve("FT_Read");
    ftWrite            = (tWrite)           ftLib.resolve("FT_Write");
    ftSetBitMode       = (tSetBitMode)      ftLib.resolve("FT_SetBitMode");
    ftSetTimeouts      = (tSetTimeouts)     ftLib.resolve("FT_SetTimeouts");
    ftSetLatencyTimer  = (tSetLatencyTimer) ftLib.resolve("FT_SetLatencyTimer");
    ftSetUSBParameters = (tSetUSBParameters)ftLib.resolve("FT_SetUSBParameters");
    ftGetQueueStatus   = (tGetQueueStatus)  ftLib.resolve("FT_GetQueueStatus");
    if(!ftCreateDeviceInfoList || !ftGetDeviceInfoDetail || !ftOpenEx || !ftClose || !ftRead ||
       !ftWrite || !ftSetBitMode || !ftSetTimeouts || !ftSetLatencyTimer || !ftSetUSBParameters ||
       !ftGetQueueStatus)
    {
        ftLib.unload();
        return false;
    }
    return true;
}

void FwLoader::update()
{
    QCoreApplication::processEvents();
}

void FwLoader::sleepMs(int ms)
{
    QElapsedTimer t;
    t.start();
    while(t.elapsed() < ms)
    {
        update();
        QThread::msleep(2);
    }
}

void FwLoader::setButtons(bool enabled)
{
    browseBtn->setEnabled(enabled);
    QString s = fileEnter->text().trimmed().toLower();
    writeBtn->setEnabled(enabled && (s.endsWith(".rbf") || s.endsWith(".hex")));
    searchBtn->setEnabled(enabled);
    restartBtn->setEnabled(enabled && usb && fl);    // only after a successful writing
}


// ------------------------------------------------------------------
//    USB helpers
// ------------------------------------------------------------------
quint32 FwLoader::queueStatus()
{
    quint32 n = 0;
    if(!usb || ftGetQueueStatus(usb, &n) != FT_OK)
        throw UsbError();
    return n;
}

QByteArray FwLoader::usbRead(int n)
{
    QByteArray b(n, 0);
    quint32 got = 0;
    if(!usb || ftRead(usb, b.data(), (quint32)n, &got) != FT_OK)
        throw UsbError();
    b.resize((int)got);
    return b;
}

void FwLoader::usbWrite(const QByteArray &d)
{
    quint32 done = 0;
    if(!usb || ftWrite(usb, (void *)d.constData(), (quint32)d.size(), &done) != FT_OK)
        throw UsbError();
}

void FwLoader::usbFlush()
{
    quint32 n = queueStatus();
    if(n)
        usbRead((int)n);
}

// Wait until n bytes are in the receive queue, keep the window alive
bool FwLoader::waitReply(int n, double timeout)
{
    QElapsedTimer t;
    t.start();
    while(t.elapsed() < timeout * 1000.0)
    {
        if(queueStatus() >= (quint32)n)
            return true;
        update();
        QThread::msleep(2);
    }
    return false;
}

// Send a message and compare the 32-byte answer
FwLoader::Result FwLoader::transact(const QByteArray &message, const QByteArray &expect, double timeout)
{
    usbFlush();
    usbWrite(message);
    if(!waitReply(REPLY_LEN, timeout))
        return TR_TIMEOUT;
    QByteArray reply = usbRead(REPLY_LEN);
    if(reply != expect)
        return TR_BAD;
    return TR_OK;
}

void FwLoader::deviceResetAndClose()
{
    bool had = (usb != 0);
    if(usb)
    {
        ftSetBitMode(usb, 255, 0);      // reset the FIFO mode (protocol, section 2)
        ftClose(usb);
    }
    usb = 0;
    if(had)
        emit deviceHeld(false);
}

// PREAMBLE + 3 letters + the rest, filled with zeros to 32 bytes
QByteArray FwLoader::packet(const char *cmd, const QByteArray &rest)
{
    QByteArray p = preamble() + QByteArray(cmd, 3) + rest;
    if(p.size() < 32)
        p += QByteArray(32 - p.size(), 0);
    return p;
}

// ------------------------------------------------------------------
//    Quit
// ------------------------------------------------------------------
void FwLoader::onRestart()
{
    if(busy || !usb || !fl)
        return;
    shutdown();                         // RFW: the device restarts with the new FirmWare
    midleMsg->setText("The device restarts with the new FirmWare.\nPress Start in the main window.");
    browseBtn->setEnabled(false);
    writeBtn->setEnabled(false);
    restartBtn->setEnabled(false);
}

// Releases the device (Start in the main window, the program closes). As QUIT of the script:
// after a successful writing the device restarts with the new FirmWare (RFW).
void FwLoader::shutdown()
{
    if(usb)
    {
        if(fl)
        {
            try { usbWrite(packet("RFW")); }        // start the working FirmWare
            catch(UsbError &) { fl = false; }
            QThread::msleep(300);
        }
        deviceResetAndClose();
    }
    fl = false;
    if(restartBtn)
    {
        browseBtn->setEnabled(false);
        writeBtn->setEnabled(false);
        restartBtn->setEnabled(false);
    }
}

// ------------------------------------------------------------------
//    Search
// ------------------------------------------------------------------
void FwLoader::onSearch()
{
    emit releaseDevice();               // the receiver stops and closes the USB connection
    deviceResetAndClose();
    fl = false;
    if(!loadD2xx())
    {
        midleMsg->setText("FTDI driver error");
        return;
    }
    bool status = false;
    quint32 enumN = 0;
    if(ftCreateDeviceInfoList(&enumN) != FT_OK)     // quantity of FTDI devices
    {
        midleMsg->setText("FTDI driver error");
        return;
    }
    if(enumN == 0)
    {
        midleMsg->setText("No device found");
        return;
    }
    else if(enumN > 5)
    {
        midleMsg->setText(QString("Too many FTDI devices found (%1)").arg(enumN));
        return;
    }
    QString text = (enumN == 1) ? QString("Was found %1 device:").arg(enumN)
                                : QString("Were found %1 devices:").arg(enumN);
    midleMsg->setText(text);
    update();
    for(quint32 i = 0; i < enumN; i++)  // Searching and opening the needed device
    {
        quint32 flags = 0, type = 0, id = 0, loc = 0;
        char serial[16] = { 0 };
        char descr[64] = { 0 };
        FT_HANDLE tmp = 0;
        ftGetDeviceInfoDetail(i, &flags, &type, &id, &loc, serial, descr, &tmp);
        const QString sn = QString::fromLatin1(serial);
        const QString ds = QString::fromLatin1(descr);
        if(ds == "SDR-Micron" && usb == 0)
        {
            QString addText = "(Ready)";
            try
            {
                FT_HANDLE h = 0;
                if(ftOpenEx((void *)serial, FT_OPEN_BY_SERIAL_NUMBER, &h) != FT_OK || !h)
                    throw UsbError();
                usb = h;
                emit deviceHeld(true);
                ftSetBitMode(usb, 255, 0);          // reset
                sleepMs(100);
                ftSetBitMode(usb, 255, 64);         // FT232H synchronous FIFO mode
                ftSetTimeouts(usb, 100, 100);       // read, write
                ftSetLatencyTimer(usb, 2);
                ftSetUSBParameters(usb, 64, 64);
                sleepMs(700);                       // entering the bootloader mode
                QByteArray message = packet("SBL");
                Result r = transact(message, message, 0.5);
                if(r == TR_OK)
                    status = true;
                else if(r == TR_TIMEOUT)
                    addText = "(Bootloader entry error 1)";
                else
                    addText = "(Bootloader entry error 2)";
            }
            catch(UsbError &)
            {
                addText = "(USB error)";
                deviceResetAndClose();
            }
            text += QString("\n%1: SN = %2, %3 %4").arg(i + 1).arg(sn).arg(ds).arg(addText);
        }
        else
            text += QString("\n%1: SN = %2, %3").arg(i + 1).arg(sn).arg(ds);
        midleMsg->setText(text);
        update();
    }
    if(usb && status)
    {
        browseBtn->setEnabled(true);
        QString s = fileEnter->text().trimmed().toLower();
        writeBtn->setEnabled(s.endsWith(".rbf") || s.endsWith(".hex"));
    }
    else
    {
        browseBtn->setEnabled(false);
        writeBtn->setEnabled(false);
    }
}

// ------------------------------------------------------------------
//    Browse
// ------------------------------------------------------------------
void FwLoader::onBrowse()
{
    // the folder of the field (a folder itself, or the folder of a file); none: the desktop
    const QFileInfo fi(fileEnter->text().trimmed());
    QString start = fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath();
    if(fileEnter->text().trimmed().isEmpty() || !QFileInfo(start).isDir())
        start = desktopDir();
    QString path = QFileDialog::getOpenFileName(this, "Select file", start,
        "FirmWare files (*.rbf *.hex);;FPGA rbf files (*.rbf);;MCU hex files (*.hex)");
    if(path.isEmpty())
        fileEnter->setText(desktopDir());
    else
        fileEnter->setText(QDir::toNativeSeparators(path));
    QString s = path.toLower();
    writeBtn->setEnabled(s.endsWith(".rbf") || s.endsWith(".hex"));
}

// ------------------------------------------------------------------
//    Erase + write, one attempt. Returns an empty string on success or an error text.
// ------------------------------------------------------------------
QString FwLoader::eraseAndWrite(const QByteArray &rbf, int pages, int sectors)
{
    // Erase. Every ERS also resets the page pointer of the loader to the
    // start of the working FirmWare area, so all sectors are erased first.
    for(int cnt = 0; cnt < sectors; cnt++)
    {
        midleMsg->setText(QString("Erasing FLASH memory...\n%1 sector from %2").arg(cnt + 1).arg(sectors));
        update();
        QByteArray message = packet("ERS", QByteArray(1, (char)cnt));
        Result r = transact(message, message, ERASE_TIMEOUT);
        if(r != TR_OK)
            return QString("Erasing error, sector %1").arg(cnt + 1) +
                   (r == TR_TIMEOUT ? " (no answer)" : " (wrong answer)");
    }

    // Write
    const QByteArray header = packet("WPD");
    for(int cnt = 0; cnt < pages; cnt++)
    {
        if(cnt % 8 == 0 || cnt == pages - 1)
        {
            midleMsg->setText(QString("Writing FirmWare...\n%1 page from %2").arg(cnt + 1).arg(pages));
            update();
        }
        QByteArray message = header + rbf.mid(cnt * PAGE_SIZE, PAGE_SIZE);
        int tries = 0;
        for(;;)
        {
            Result r = transact(message, header, PAGE_TIMEOUT);
            if(r == TR_OK)
                break;
            if(r == TR_BAD)
                // a wrong answer: the state of the loader is unknown
                return QString("Writing error, page %1 (wrong answer)").arg(cnt + 1);
            // no answer: wait a bit more - a late answer means the page is written
            if(waitReply(REPLY_LEN, LATE_REPLY))
            {
                if(usbRead(REPLY_LEN) == header)
                    break;
                return QString("Writing error, page %1 (wrong answer)").arg(cnt + 1);
            }
            // really no answer: the page was not written (the loader answers
            // only after a successful write + verify), it is safe to repeat it
            tries++;
            if(tries >= PAGE_RETRIES)
                return QString("Writing error, page %1 (no answer)").arg(cnt + 1);
        }
    }
    return QString();
}

// ------------------------------------------------------------------
//    PIC (MCU) working firmware: hex file -> PIC loader via PWR / PRD
// ------------------------------------------------------------------
// Intel hex -> {word address: 14-bit value}
bool FwLoader::mcuReadHex(const QString &name, HexMem &mem, QString *err)
{
    QFile f(name);
    if(!f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        *err = f.errorString();
        return false;
    }
    mem.clear();
    int base = 0;
    int ln = 0;
    while(!f.atEnd())
    {
        QString line = QString::fromLatin1(f.readLine()).trimmed();
        ln++;
        if(line.isEmpty())
            continue;
        if(line[0] != ':' || line.size() < 11 || (line.size() - 1) % 2)
        {
            *err = QString("line %1: not a hex record").arg(ln);
            return false;
        }
        QVector<int> rec;
        for(int i = 1; i < line.size(); i += 2)
        {
            bool ok = false;
            int v = line.mid(i, 2).toInt(&ok, 16);
            if(!ok)
            {
                *err = QString("line %1: not a hex record").arg(ln);
                return false;
            }
            rec.append(v);
        }
        int sum = 0;
        for(int v : rec)
            sum += v;
        if(sum & 0xFF)
        {
            *err = QString("line %1: checksum error").arg(ln);
            return false;
        }
        const int cnt = rec[0], addr = (rec[1] << 8) | rec[2], typ = rec[3];
        if(rec.size() < 4 + cnt)
        {
            *err = QString("line %1: not a hex record").arg(ln);
            return false;
        }
        if(typ == 0x00)
        {
            const int a = base + addr;
            for(int i = 0; i < cnt; i++)
            {
                const int w = (a + i) / 2;
                int v = mem.value(w, 0);
                const int b = rec[4 + i];
                if((a + i) & 1)
                    v = (v & 0x00FF) | (b << 8);
                else
                    v = (v & 0xFF00) | b;
                mem[w] = v;
            }
        }
        else if(typ == 0x04)
            base = ((rec[4] << 8) | rec[5]) << 16;
        else if(typ == 0x01)
            break;
    }
    for(HexMem::iterator it = mem.begin(); it != mem.end(); ++it)
        it.value() &= 0x3FFF;
    return true;
}

int FwLoader::mcuCrc16(int crc, int b)
{
    crc ^= b << 8;
    for(int i = 0; i < 8; i++)
    {
        if(crc & 0x8000)
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF;
        else
            crc = (crc << 1) & 0xFFFF;
    }
    return crc;
}

// Checks the image. Returns an error text or an empty string; words from 0x4000
QString FwLoader::mcuPrepare(const HexMem &mem, QVector<int> &words)
{
    int maxUsed = -1, minLow = -1;
    bool passport = false;
    for(HexMem::const_iterator it = mem.begin(); it != mem.end(); ++it)
    {
        const int w = it.key(), v = it.value();
        if(v == MCU_BLANK)
            continue;
        if(w >= MCU_APP_START && w < MCU_APP_END)
            maxUsed = qMax(maxUsed, w);
        else if(w >= 0x0002 && w < MCU_APP_START)
            minLow = (minLow < 0) ? w : qMin(minLow, w);
        else if(w >= MCU_APP_END && w < MCU_CFG)
            passport = true;
    }
    if(maxUsed < 0)
        return "No MCU FirmWare code at 0x4000 and above";
    if(minLow >= 0)
        return "MCU FirmWare has code below 0x4000 (0x" + QString("%1").arg(minLow, 4, 16, QChar('0')).toUpper() + ")";
    if(passport)
        return "MCU FirmWare uses the passport row 0x7FE0";
    if(mem.value(MCU_APP_START, MCU_BLANK) == MCU_BLANK || mem.value(0x4004, MCU_BLANK) == MCU_BLANK)
        return "MCU FirmWare: no entry at 0x4000 / 0x4004";
    const int length = maxUsed - MCU_APP_START + 1;
    words.resize(length);
    for(int i = 0; i < length; i++)
        words[i] = mem.value(MCU_APP_START + i, MCU_BLANK);
    return QString();
}

// 3 characters of the version from the file name: Micron_MCU_fw_0.2.hex -> '0.2'
QString FwLoader::mcuVersion(const QString &fname)
{
    QString base = fname.mid((int)strlen(MCU_PREFIX));
    if(base.toLower().endsWith(".hex"))
        base.chop(4);
    while(!base.isEmpty() && (base[0] == '_' || base[0] == '-' || base[0] == ' '))
        base.remove(0, 1);
    if(base.size() >= 3)
        return base.left(3);
    return "---";
}

bool FwLoader::readPacket32(double timeout, QByteArray &r)
{
    if(timeout <= 0 || !waitReply(REPLY_LEN, timeout))
        return false;
    r = usbRead(REPLY_LEN);
    return true;
}

// One request to the PIC loader. data = operation + arguments. d = the data of the answer frame
bool FwLoader::mcuRequest(const QByteArray &data, double timeout, QByteArray &d)
{
    int s = data.size();
    for(char c : data)
        s += (unsigned char)c;
    QByteArray frame;
    frame.append((char)0x10);
    frame.append((char)data.size());
    frame.append(data);
    frame.append((char)(s & 0xFF));
    const QByteArray header = packet("PWR", QByteArray(1, (char)frame.size()));
    usbFlush();
    usbWrite(header + frame);
    QByteArray r;
    if(!readPacket32(0.5, r) || r != header)        // the FPGA loader did not take it
        return false;
    QElapsedTimer t;
    t.start();
    const QByteArray pre = preamble();
    for(;;)
    {
        if(!readPacket32(timeout - t.elapsed() / 1000.0, r))
            return false;
        if(r.left(8) != pre || r.mid(8, 3) != "PRD")
            continue;
        const int n = (unsigned char)r[11];
        const QByteArray f = r.mid(12, n);
        if(n < 4 || f.size() != n || (unsigned char)f[0] != 0x11 || (unsigned char)f[1] != n - 3)
            continue;
        int sum = 0;
        for(int i = 1; i < n - 1; i++)
            sum += (unsigned char)f[i];
        if((sum & 0xFF) != (unsigned char)f[n - 1])
            continue;
        d = f.mid(2, n - 3);
        if(!d.isEmpty() && d[0] == data[0])            // the answer to this operation
            return true;
    }
}

static int ub(const QByteArray &d, int i)
{
    return (i < d.size()) ? (unsigned char)d[i] : -1;
}

// Writes the PIC working firmware. Returns an empty string or an error text.
QString FwLoader::mcuWrite(const QVector<int> &words, const QString &verIn)
{
    QByteArray ver = verIn.toLatin1().left(3);
    while(ver.size() < 3)
        ver.append('-');
    // INFO: the PIC loader is there and has the expected memory map
    QByteArray d;
    if(!mcuRequest(QByteArray(1, (char)0x01), MCU_CRC_TIMEOUT, d) || d.size() < 14 || ub(d, 1) != 0)
        return "MCU loader does not answer";
    if(((ub(d, 5) << 8) | ub(d, 6)) != MCU_APP_START ||
       ((ub(d, 7) << 8) | ub(d, 8)) != MCU_APP_END || ub(d, 9) != MCU_ROW)
        return "MCU loader: unexpected memory map";

    // INVALIDATE: the passport is erased first
    if(!mcuRequest(QByteArray(1, (char)0x02), MCU_TIMEOUT, d) || ub(d, 1) != 0)
        return "MCU FirmWare erase error";

    // blocks (rows of 32 words); a row write can be repeated safely
    const int rows = (words.size() + MCU_ROW - 1) / MCU_ROW;
    for(int r = 0; r < rows; r++)
    {
        if(r % 4 == 0 || r == rows - 1)
        {
            midleMsg->setText(QString("Writing MCU FirmWare...\n%1 block from %2").arg(r + 1).arg(rows));
            update();
        }
        const int addr = MCU_APP_START + r * MCU_ROW;
        QByteArray data;
        data.append((char)0x03);
        data.append((char)(addr >> 8));
        data.append((char)(addr & 0xFF));
        for(int i = 0; i < MCU_ROW; i++)
        {
            const int k = r * MCU_ROW + i;
            const int w = (k < words.size()) ? words[k] : MCU_BLANK;
            data.append((char)(w & 0xFF));
            data.append((char)(w >> 8));
        }
        int tries = 0;
        for(;;)
        {
            bool got = mcuRequest(data, MCU_TIMEOUT, d);
            if(got && ub(d, 1) == 0)
                break;
            if(got && ub(d, 1) == 2)
                return QString("MCU FirmWare: wrong address, block %1").arg(r + 1);
            tries++;
            if(tries >= MCU_RETRIES)
                return QString("MCU writing error, block %1").arg(r + 1);
        }
    }

    // FINISH: the PIC checks the CRC of the whole area and writes the passport
    int crc = 0xFFFF;
    for(int w : words)
    {
        crc = mcuCrc16(crc, w & 0xFF);
        crc = mcuCrc16(crc, w >> 8);
    }
    const int n = words.size();
    midleMsg->setText("Checking MCU FirmWare...");
    update();
    QByteArray fin;
    fin.append((char)0x04);
    fin.append((char)(n >> 8));
    fin.append((char)(n & 0xFF));
    fin.append((char)(crc >> 8));
    fin.append((char)(crc & 0xFF));
    fin.append(ver);
    if(!mcuRequest(fin, MCU_CRC_TIMEOUT, d))
        return "MCU FirmWare check: no answer";
    if(ub(d, 1) == 4)
        return "MCU FirmWare check: CRC error";
    if(ub(d, 1) != 0)
        return "MCU FirmWare check error";
    return QString();
}

void FwLoader::writeMcu(const QString &path, const QString &fname)
{
    fl = false;
    HexMem mem;
    QString e;
    if(!mcuReadHex(path, mem, &e))
    {
        midleMsg->setText("Can not read the MCU hex file\n" + e);
        return;
    }
    QVector<int> words;
    e = mcuPrepare(mem, words);
    if(!e.isEmpty())
    {
        midleMsg->setText(e + "\nPlease select correct FirmWare file");
        return;
    }
    const QString ver = mcuVersion(fname);

    setButtons(false);
    busy = true;
    QElapsedTimer t0;
    t0.start();
    QString err;
    try
    {
        err = mcuWrite(words, ver);
    }
    catch(UsbError &)
    {
        err = "USB connection error";
    }
    busy = false;

    if(err.isEmpty())
    {
        fl = true;
        midleMsg->setText(QString("The writing MCU FirmWare %1 was successfully done (%2 s).\n")
                              .arg(ver).arg(qRound(t0.elapsed() / 1000.0)) +
                          "Click \"Restart\" for changes take effect.");
    }
    else
        midleMsg->setText(err + "\nPlease check the connection and try again.\n"
                                "The loader stays active, the device can be written again.");
    setButtons(true);
}

// ------------------------------------------------------------------
//    Write FW
// ------------------------------------------------------------------
void FwLoader::onWrite()
{
    if(busy || !usb)
        return;
    fl = false;
    const QString path = QDir::fromNativeSeparators(fileEnter->text().trimmed());
    const QString f = path.section('/', -1);
    if(f.startsWith(QString::fromLatin1(MCU_PREFIX)))      // PIC working firmware (.hex)
    {
        writeMcu(path, f);
        return;
    }
    if(!f.startsWith("Micron"))
    {
        const QString memText = midleMsg->text();
        midleMsg->setText("Incorrect file\nPlease select correct FirmWare file and try again");
        setButtons(false);
        sleepMs(3000);
        setButtons(true);
        midleMsg->setText(memText);
        return;
    }
    writeRbf(path);
}

void FwLoader::writeRbf(const QString &path)
{
    QFile fh(path);                     // open RBF file
    if(!fh.open(QIODevice::ReadOnly))
    {
        midleMsg->setText("Can not read the file");
        return;
    }
    QByteArray rbf = fh.readAll();
    fh.close();
    if(rbf.isEmpty())
    {
        midleMsg->setText("The file is empty");
        return;
    }
    if(rbf.size() > MAX_FW_SIZE)
    {
        midleMsg->setText(QString("The file is too large: %1 bytes\nMaximum for the FirmWare area: %2 bytes")
                              .arg(rbf.size()).arg(MAX_FW_SIZE));
        return;
    }

    const int pages = (rbf.size() + PAGE_SIZE - 1) / PAGE_SIZE;         // round up
    rbf.append(QByteArray(pages * PAGE_SIZE - rbf.size(), (char)0xFF)); // pad the last page
    const int sectors = (pages + SECTOR_PAGES - 1) / SECTOR_PAGES;      // round up

    setButtons(false);
    busy = true;
    QString err;
    QElapsedTimer t0;
    t0.start();
    try
    {
        for(int attempt = 0; attempt < WRITE_ATTEMPTS; attempt++)
        {
            err = eraseAndWrite(rbf, pages, sectors);
            if(err.isEmpty())
                break;
            if(attempt < WRITE_ATTEMPTS - 1)
            {
                midleMsg->setText(err + "\nRetrying from the beginning...");
                update();
                sleepMs(1000);
            }
        }
    }
    catch(UsbError &)
    {
        err = "USB connection error";
    }
    busy = false;

    if(err.isEmpty())
    {
        fl = true;
        midleMsg->setText(QString("The writing FirmWare was successfully done (%1 s).\n")
                              .arg(qRound(t0.elapsed() / 1000.0)) +
                          "Click \"Restart\" for changes take effect.");
    }
    else
        midleMsg->setText(err + "\nPlease check the connection and try again.\n"
                                "The loader stays active, the device can be written again.");
    setButtons(true);
}

// ------------------------------------------------------------------
//    Logo (logo_test.py): PIC packet, CMD = 1, 6 characters left aligned, zeros after
// ------------------------------------------------------------------
void FwLoader::onLogo()
{
    const QByteArray text = logoEnter->text().trimmed().toUpper().toLatin1().left(6);
    if(text.isEmpty())
        return;
    if(busy)
    {
        logoMsg->setText("FirmWare writing is in progress.");
        return;
    }
    if(usb)
    {
        // the bootloader has the device: the logo goes to the working FirmWare
        logoMsg->setText("The device is in the bootloader.\nRestart it first.");
        return;
    }
    // at most 6 characters (more do not fit on the screen), then zeros: 0 ends the text, so
    // the 7th data byte is always 0
    QByteArray data = text.left(6);
    data.append(QByteArray(7 - data.size(), 0));            // 7 data bytes, zero padded
    Q_ASSERT(data.size() == 7 && data.at(6) == char(0));
    const QByteArray msg = packet("PIC", QByteArray(1, (char)1) + QByteArray(4, 0) + data);
    if(msg.size() != 32)
    {
        logoMsg->setText(QString("Wrong packet length: %1").arg(msg.size()));
        return;
    }
    // the receiver has the device open (also after Stop): through its connection
    if(packetSender && packetSender(msg))
    {
        logoMsg->setText("The logo text is now \"" + QString::fromLatin1(text) + "\".\n(logo screen: button P1 on the microphone)");
        return;
    }
    // else: open the device as logo_test.py does
    if(!loadD2xx())
    {
        logoMsg->setText("FTDI driver error");
        return;
    }
    quint32 n = 0;
    if(ftCreateDeviceInfoList(&n) != FT_OK)
    {
        logoMsg->setText("FTDI driver error");
        return;
    }
    FT_HANDLE h = 0;
    for(quint32 i = 0; i < n && !h; i++)
    {
        quint32 flags = 0, type = 0, id = 0, loc = 0;
        char serial[16] = { 0 };
        char descr[64] = { 0 };
        FT_HANDLE tmp = 0;
        ftGetDeviceInfoDetail(i, &flags, &type, &id, &loc, serial, descr, &tmp);
        if(QString::fromLatin1(descr) == "SDR-Micron")
            if(ftOpenEx((void *)serial, FT_OPEN_BY_SERIAL_NUMBER, &h) != FT_OK)
                h = 0;
    }
    if(!h)
    {
        logoMsg->setText("SDR-Micron not found");
        return;
    }
    ftSetBitMode(h, 255, 0);            // reset
    ftSetBitMode(h, 255, 64);           // synchronous FIFO mode
    ftSetTimeouts(h, 100, 100);
    ftSetLatencyTimer(h, 2);
    ftSetUSBParameters(h, 64, 64);
    sleepMs(500);
    quint32 q = 0;
    if(ftGetQueueStatus(h, &q) == FT_OK && q)               // clear the receive buffer
    {
        QByteArray junk((int)q, 0);
        quint32 got = 0;
        ftRead(h, junk.data(), q, &got);
    }
    quint32 done = 0;
    const bool ok = ftWrite(h, (void *)msg.constData(), (quint32)msg.size(), &done) == FT_OK &&
                    done == (quint32)msg.size();
    sleepMs(100);
    ftSetBitMode(h, 255, 0);            // reset the FIFO mode before closing
    ftClose(h);
    logoMsg->setText(ok ? "The logo text is now \"" + QString::fromLatin1(text) + "\".\n(logo screen: button P1 on the microphone)"
                        : QString("USB error, the logo was not sent"));
}
