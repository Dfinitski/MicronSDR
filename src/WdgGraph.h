
/*
 * This file is part of MicronSDR, a modified version of ExpertSDR
 *
 * MicronSDR is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 *
 * MicronSDR is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with GNU Radio; see the file COPYING.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street,
 * Boston, MA 02110-1301, USA.
 *
 *
 * Copyright (C) 2012 Valery Mikhaylovsky
 * The authors can be reached by email at maksimus1210@gmail.com
 */
#ifndef WDGGRAPH_H
#define WDGGRAPH_H

#include <QtGlobal>

#include <QtWidgets/QWidget>

#include <QPointer>
#include <functional>
#include "Panarama.h"
#include "Options.h"
#include "ui_WdgGraph.h"

class WdgGraph : public QWidget
{
    Q_OBJECT

public:
    WdgGraph(Options *p,QWidget *parent = 0);
    Panarama  *pGl;
    void resizeEvent(QResizeEvent *event);
    void setBottomWidget(QWidget *w);   // a strip under the panorama (FT: the waterfall of the mode)
    void setBottomHeight(int h);
    int  bottomHeight() const;
    // v416 (AetherSDR's FTX view): while FTX is on, the panorama and its dB strip hidden: the
    // FT waterfall (the bottom widget) on top at ftxWfHeight (4 periods of the mode, at most 60 %
    // of the height), the map (FtxMapView) under it
    void setFtxMap(QWidget *map);
    void setFtxView(bool on);
    void setFtxWaterfallHeight(int h);
    bool ftxView() const { return ftxOn; }
    bool eventFilter(QObject *o, QEvent *e);
    DbScale *scale() const { return dbScale; }     // v338: the dB / time scale strip
    bool moveWindowBy(QMouseEvent *e);  // v358: a press that moves the popped out window

public:
    Ui::WdgGraphClass ui;
private:
    QPointer<QWidget> bottom;           // (gone when its owner deletes it)
    DbScale *dbScale = nullptr;         // v335: the dB scale beside the panorama (v336: at the right)
public:
    // v356: the panorama's button row at the top right (AetherSDR PanadapterHeader), centred over
    // the dB strip as far as it fits
    QWidget     *panHeader = nullptr;
    // v363: one row - docked: the arrow up-right (pop out) and the curved arrow (pop out and
    // minimize the main window, 1.5 times wide); popped out: the arrow down-left (dock) and the
    // filled square, the place by which the window is dragged (no action). No cross, no maximize.
    QPushButton *pbPanPopOut = nullptr;
    QPushButton *pbPanPopOutMin = nullptr;
    QPushButton *pbPanGrip = nullptr;
    // v372: at the bottom right of the waterfall, as AetherSDR's MicronSDR branch (build 966):
    // [-] the view's width [+] on a half-transparent backdrop - the buttons step the width
    // (24, 48, 96 ... kHz, Panarama::stepViewWidth), the text is the width shown
    QWidget     *panZoomGroup = nullptr;
    QLabel      *lbViewWidth = nullptr;
    void refreshViewWidth();
    void setFloating(bool on);
private:
    int bottomH = 170;
    QPointer<QWidget> ftxMap;           // v416
    bool ftxOn = false;
    int ftxWfH = 202;
    void layoutChildren();
};

// v357: the window of the panorama popped out (AetherSDR PanFloatingWindow): a top-level window
// of its own (its own taskbar button, minimized on its own, the main window may cover it); closing
// it docks the panorama back. Without the system frame (Frameless) its edges size it.
class PanWindow : public QWidget
{
public:
    explicit PanWindow(QWidget *keys);  // keys: the window that gets the keys nobody here took
    QWidget *body = nullptr;            // holds the panorama (the main window's style sheet)
    std::function<void()> onClose;      // closed by the caption or the system: docked back
    bool shuttingDown = false;          // the program ends: closed without docking
protected:
    void closeEvent(QCloseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;
#endif
private:
    QPointer<QWidget> keyTarget;
};

#endif // WDGGRAPH_H
