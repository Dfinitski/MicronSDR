/*
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 *
 * ConfigFile - all the settings of the program in one file (Options -> Save / Load; by default
 * Config_1.cfg next to MicronSDR.exe). What the program remembers lives in
 *   ~/MicronSDR/Options.ini   (the windows, bands, modes, Options, panels, TCI, FT, CW, PS ...)
 *   ~/MicronSDR/SunSDR.ini    (the calibration, power correction, Drive / Tone per band ...)
 *   ~/MicronSDR/PureSignal/*.ps (the saved PureSignal corrections of the bands)
 * The .cfg (INI format) holds all keys of both files (groups "Options/..." and "Calibration/...")
 * and the correction files (group "PureSignal", base64), with "Info/Format" = MicronSDR-Config-1.
 *
 * Loading replaces those files. It is done at the start of the program, before anything reads
 * them (main.cpp: the file ~/MicronSDR/pending_load.cfg, put there by Options -> Load, which then
 * restarts the program without saving the old settings over the new ones).
 * An old Options.ini file (its first line [MainWindow]) can be loaded too: Options.ini only.
 *
 * v395: a Config_1.cfg put next to the program (e.g. brought from another computer) is offered at
 * the start even when this computer has its settings already: its content (SHA-1) is remembered in
 * ~/MicronSDR/Config_1.sig when it is loaded, refused, or written by the program itself; a
 * Config_1.cfg that is not the remembered one is asked about once (main.cpp). Without a remembered
 * one (the first start of v395) it is asked about only when it is newer than Options.ini.
 */
#ifndef CONFIGFILE_H
#define CONFIGFILE_H

#include <QString>

namespace ConfigFile
{
    QString settingsDir();                  // ~/MicronSDR
    QString defaultPath();                  // <the program folder>/Config_1.cfg
    QString pendingPath();                  // ~/MicronSDR/pending_load.cfg
    // all the settings into a file; false + why when it could not be written
    bool exportTo(const QString &file, QString *why = 0);
    // is it a settings file of ours (.cfg) or an old Options.ini?
    bool check(const QString &file, QString *why = 0);
    // the settings of a file into the settings files of the program (only before they are read)
    bool importFrom(const QString &file, QString *why = 0);
    // Options -> Default without Config_1.cfg: Options.ini removed at the restart (the built-in defaults)
    bool requestBuiltinDefaults();
    // main.cpp: a pending load done (true when there was one)
    bool applyPending();
    // v395: Config_1.cfg next to the program is not the one this computer knows (see above)
    bool defaultIsNew();
    // v395: Config_1.cfg as it is now: known (loaded, refused or written by the program)
    void rememberDefault();
    QString savedTime(const QString &file);     // "Info/Saved" of a .cfg
}

#endif // CONFIGFILE_H
