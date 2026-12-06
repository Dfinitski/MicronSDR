/*
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 *
 * Frameless - the windows of the program without the system title bar (v316), as the Options
 * window: the message boxes (QMessageBox), the dialogs and the tool windows (FT / JS8 decoders,
 * PureSignal, WB, memory, CW macro ...). Installed once on the application (main.cpp): every
 * window is converted when it is first shown (its Show event, before the native window shows):
 *   - Qt::FramelessWindowHint (on Windows the native window keeps WS_CAPTION | WS_THICKFRAME with
 *     no non-client area: Windows 11 rounds its corners, Windows 10 / 11 give it the shadow;
 *     the 1 px frame line in the colour of the theme, color.border);
 *   - a left press on an empty place of the window moves it (QWindow::startSystemMove);
 *   - the windows that are not dialogs get a caption strip of their own (the title of the window
 *     and a close button, styles/controls.qss: #framelessCaption), the dialogs close with their
 *     buttons or Esc.
 * Not converted: the main window (its own frame), popups, menus, tool tips, the file and colour
 * dialogs, and a window with the property micronFrameless = false. A window with the property
 * micronCaption = false (Options, About: their own buttons / title) gets no caption strip.
 */
#ifndef FRAMELESS_H
#define FRAMELESS_H

class QApplication;
class QWidget;

namespace Frameless
{
    void install(QApplication *app);
    void apply(QWidget *w);             // one window, before it is shown (install does it by itself)
    bool enabled();                     // installed (Options.ini [Look] Frameless, main.cpp)
    // v325: the log of a window that opens empty (a slow tablet, Windows 10): its first paint after
    // it is shown and, 1.5 s later, its state (exposed, the native window); a frameless window not
    // painted by then gets the system frame back. Called before the window is shown.
    void probe(QWidget *w);
}

#endif
