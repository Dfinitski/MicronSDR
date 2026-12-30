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

//#include "wdggraph.h"
#include "WdgGraph.h"
#include "Theme.h"
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QPushButton>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QCoreApplication>
#include <QCursor>
#include <QWindow>
#include <QLabel>
#include <QTimer>
#include <QPainter>
#include <QPainterPath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
// v367: the grip of the popped out panorama: the filled square drawn, not a glyph (the font's
// square was small and off centre on Windows) - 11 px (v370), in the middle, the glyph colours of the row
class GripButton : public QPushButton
{
public:
	using QPushButton::QPushButton;
protected:
	void paintEvent(QPaintEvent *e) override
	{
		QPushButton::paintEvent(e);					// the round field on hover (styles/panheader.qss)
		QPainter p(this);
		const int s = 11;							// v370: as large as the round field allows (was 9)
		p.fillRect(QRect((width() - s)/2, (height() - s)/2, s, s),
		           Theme::qcolor(underMouse() ? "color.text.primary" : "color.text.secondary"));
	}
};

// v368: the curved arrow (pop out and minimize the main window) drawn as well: the font's U+21AA
// was small on Windows - a hook at the left, the line to the right, its head; 11 x 9 px, centred
class HookArrowButton : public QPushButton
{
public:
	using QPushButton::QPushButton;
protected:
	void paintEvent(QPaintEvent *e) override
	{
		QPushButton::paintEvent(e);
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		QPen pen(Theme::qcolor(underMouse() ? "color.text.primary" : "color.text.secondary"), 1.6);
		pen.setCapStyle(Qt::RoundCap);
		pen.setJoinStyle(Qt::RoundJoin);
		p.setPen(pen);
		p.setBrush(Qt::NoBrush);
		const QPointF c = QRectF(rect()).center();
		const double x0 = c.x() - 5.5, x1 = c.x() + 5.5, y = c.y() + 2.5, r = 2.5;
		QPainterPath path;
		path.moveTo(x0 + r + 1.5, y - 2*r);					// the hook's end, at the top
		path.lineTo(x0 + r, y - 2*r);
		path.arcTo(QRectF(x0, y - 2*r, 2*r, 2*r), 90, 180);	// round down at the left
		path.lineTo(x1, y);									// the line to the right
		p.drawPath(path);
		p.drawLine(QPointF(x1 - 3.5, y - 3.5), QPointF(x1, y));	// the head
		p.drawLine(QPointF(x1 - 3.5, y + 3.5), QPointF(x1, y));
	}
};
}

// v372: the backdrop of the width group (AetherSDR drawZoomCornerBackdrop: "a background shielding
// from the waterfall's bright colours, not too dark, half-transparent")
class ZoomGroup : public QWidget
{
public:
	using QWidget::QWidget;
protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(14, 18, 26, 150));
		p.drawRoundedRect(QRectF(rect()), 4.0, 4.0);
	}
};

// v361: the size of the panorama's round buttons: two of them fill the inside of the dB strip
// (its edge line at the left), their glyphs larger (styles/panheader.qss)
static const int BTN = (DbScale::WIDTH - 1)/2;

WdgGraph::WdgGraph(Options *p,QWidget *parent)
    : QWidget(parent)
{
	ui.setupUi(this);
	pGl = new Panarama(p->ui.wdgPanOpt,ui.WdgGraph);
	pGl->move(0, 0);
	// v335: the dB scale beside the panorama (v336: at the right), the panorama up to its edge
	dbScale = new DbScale(pGl, ui.WdgGraph);
	// v356: the button row over the top right (AetherSDR PanadapterHeader): transparent, the
	// normal arrow over it and around the buttons, its clicks not passed to the panorama
	// (styles/panheader.qss); v357: the arrow pops the panorama out (the main window: panPopOut)
	panHeader = new QWidget(ui.WdgGraph);
	panHeader->setObjectName("panHeaderButtons");
	panHeader->setCursor(Qt::ArrowCursor);
	panHeader->setAttribute(Qt::WA_NoMousePropagation);
	panHeader->setStyleSheet(Theme::styleSheet(":/styles/panheader.qss"));
	QHBoxLayout *row = new QHBoxLayout(panHeader);
	row->setContentsMargins(0, 0, 0, 0);
	row->setSpacing(0);							// v361: two 17 px buttons fill the strip, centred
	auto button = [this, row](const QString &glyph, const QString &tip, QPushButton *own = nullptr) {
		QPushButton *b = own ? own : new QPushButton(glyph, panHeader);
		b->setToolTip(tip);
		b->setFixedSize(BTN, BTN);
		b->setCursor(Qt::ArrowCursor);			// v367: the normal arrow on them (was the hand)
		b->setFocusPolicy(Qt::NoFocus);
		row->addWidget(b);
		return b;
	};
	pbPanPopOut = button(QString(QChar(0x2b08)), tr("Pop out panadapter"));	// the arrow up-right (v357: pops it out)
	panHeader->installEventFilter(this);		// v358: moves the popped out window
	// v359: the curved arrow (AetherSDR ANAN build 977): pops the panorama out and minimizes the
	// main window; docked only (v363: in the top row, where the cross was; v364: a button of the
	// row's size, not stretched - the two fill the dB strip, centred)
	pbPanPopOutMin = button(QString(), tr("Pop out panadapter and minimize the main window"),
	                        new HookArrowButton(panHeader));	// v368: drawn (HookArrowButton)
	pbPanPopOutMin->setObjectName("panFloatAndMinimize");
	// v363: popped out, the filled square: the window is dragged by it (no action)
	pbPanGrip = button(QString(), tr("Drag to move the panadapter window"), new GripButton(panHeader));
	pbPanGrip->setObjectName("panGrip");
	pbPanGrip->installEventFilter(this);
	setFloating(false);
	panHeader->raise();
	// v372: [-] width [+] at the bottom right of the waterfall (AetherSDR MicronSDR branch)
	// v375: a child of the panorama itself, as in AetherSDR (its buttons are children of the
	// spectrum): over the panorama's GPU picture it is blended - half-transparent, its corners
	// round; a sibling over it got the field of their parent under it (opaque, square)
	panZoomGroup = new ZoomGroup(pGl);
	panZoomGroup->setObjectName("panZoomGroup");
	panZoomGroup->setCursor(Qt::ArrowCursor);
	panZoomGroup->setAttribute(Qt::WA_NoMousePropagation);
	panZoomGroup->setStyleSheet(Theme::styleSheet(":/styles/panzoom.qss"));
	QHBoxLayout *zl = new QHBoxLayout(panZoomGroup);
	zl->setContentsMargins(5, 3, 5, 3);			// the backdrop round the row (AetherSDR: -5, -3)
	zl->setSpacing(4);
	auto zoomButton = [this, zl](const QString &glyph, const QString &tip, int dir) {
		QPushButton *b = new QPushButton(glyph, panZoomGroup);
		b->setObjectName(dir < 0 ? "panWidthDown" : "panWidthUp");
		b->setToolTip(tip);
		b->setFixedSize(20, 20);
		b->setCursor(Qt::ArrowCursor);
		b->setFocusPolicy(Qt::NoFocus);
		connect(b, &QPushButton::clicked, this, [this, dir]() {
			if(pGl->stepViewWidth(dir))
				refreshViewWidth();
		});
		zl->addWidget(b);
	};
	zoomButton(QString(QChar(0x2212)), tr("Narrower view: the next width down of 24, 48, 96, 192 ... kHz"), -1);
	lbViewWidth = new QLabel(panZoomGroup);
	lbViewWidth->setObjectName("panViewWidth");
	lbViewWidth->setAlignment(Qt::AlignCenter);
	lbViewWidth->setFixedHeight(20);
	lbViewWidth->setToolTip(tr("Width of the view shown"));
	zl->addWidget(lbViewWidth);
	zoomButton("+", tr("Wider view: the next width up of 24, 48, 96, 192 ... kHz"), +1);
	// the width follows every way of zooming (the mouse, the memories, FT): a light poll, as
	// AetherSDR's (250 ms)
	QTimer *t = new QTimer(this);
	t->setInterval(250);
	connect(t, &QTimer::timeout, this, &WdgGraph::refreshViewWidth);
	t->start();
	refreshViewWidth();
}

// v372: the width of the view in the label (AetherSDR: "%1kHz", one decimal under 10 kHz); the label
// as wide as its text
void WdgGraph::refreshViewWidth()
{
	if(!lbViewWidth)
		return;
	const double khz = pGl->viewSpanHz()/1000.0;
	const QString text = khz < 10.0 ? QString("%1kHz").arg(khz, 0, 'f', 1)
	                                : QString("%1kHz").arg(qRound(khz));
	if(lbViewWidth->text() == text)
		return;
	lbViewWidth->setText(text);
	lbViewWidth->ensurePolished();
	lbViewWidth->setFixedWidth(lbViewWidth->fontMetrics().horizontalAdvance(text) + 1);
	layoutChildren();
}

// v359: the buttons as docked or popped out (AetherSDR PanadapterApplet::setFloatingState)
void WdgGraph::setFloating(bool on)
{
	pbPanPopOut->setText(QString(QChar(on ? 0x2b0b : 0x2b08)));	// the arrow down-left / up-right
	pbPanPopOut->setToolTip(on ? tr("Dock panadapter (restores the main window if minimized)")
	                           : tr("Pop out panadapter"));
	pbPanPopOutMin->setVisible(!on);
	pbPanGrip->setVisible(on);
	layoutChildren();
}

// v358: the popped out panorama (PanWindow) has no caption strip: a press on the place of the
// button row (not on a button) moves its window
bool WdgGraph::moveWindowBy(QMouseEvent *e)
{
	QWidget *w = window();
	if(e->button() != Qt::LeftButton || !w || w->objectName() != QLatin1String("panWindow") || !w->windowHandle())
		return false;
	w->windowHandle()->startSystemMove();
	return true;
}

void WdgGraph::resizeEvent(QResizeEvent *event)
{
	ui.WdgGraph->resize(event->size().width(), event->size().height());   // (the time machine strip is gone)
	layoutChildren();
}

// a strip at the bottom of the panorama (the FT waterfall): its own widget, the panorama shorter
// while it is shown
void WdgGraph::setBottomWidget(QWidget *w)
{
	if(bottom)
		bottom->removeEventFilter(this);
	bottom = w;
	if(bottom)
	{
		bottom->setParent(ui.WdgGraph);
		bottom->setWindowFlags(Qt::Widget);
		bottom->installEventFilter(this);
	}
	layoutChildren();
}

void WdgGraph::setBottomHeight(int h)
{
	bottomH = h;
	layoutChildren();
}

int WdgGraph::bottomHeight() const
{
	return bottomH;
}

// v416: the FTX view (see WdgGraph.h)
void WdgGraph::setFtxMap(QWidget *map)
{
	ftxMap = map;
	if(ftxMap)
	{
		ftxMap->setParent(ui.WdgGraph);
		ftxMap->setWindowFlags(Qt::Widget);
		ftxMap->setVisible(ftxOn);
	}
	layoutChildren();
}

void WdgGraph::setFtxView(bool on)
{
	if(ftxOn == on)
		return;
	ftxOn = on;
	pGl->setVisible(!on);
	dbScale->setVisible(!on);
	if(panHeader)
		panHeader->setVisible(!on);
	if(ftxMap)
		ftxMap->setVisible(on);
	layoutChildren();
}

void WdgGraph::setFtxWaterfallHeight(int h)
{
	ftxWfH = qMax(60, h);
	layoutChildren();
}

bool WdgGraph::eventFilter(QObject *o, QEvent *e)
{
	if(o == bottom && (e->type() == QEvent::Show || e->type() == QEvent::Hide))
		layoutChildren();
	if((o == panHeader || o == pbPanGrip) && e->type() == QEvent::MouseButtonPress
	   && moveWindowBy(static_cast<QMouseEvent *>(e)))
		return true;
	return QWidget::eventFilter(o, e);
}

void WdgGraph::layoutChildren()
{
	const int W = ui.WdgGraph->width(), H = ui.WdgGraph->height();
	if(ftxOn)
	{
		// v416: the FTX view -- the waterfall on top (4 periods, at most 60 % of the height), the
		// map under it; the panorama, its dB strip and its buttons hidden (setFtxView)
		int wh = 0;
		if(bottom && bottom->isVisibleTo(ui.WdgGraph))
		{
			wh = qBound(60, ftxWfH, qMax(60, H * 6 / 10));
			bottom->setGeometry(0, 0, W, wh);
		}
		if(ftxMap)
		{
			ftxMap->setGeometry(0, wh, W, qMax(0, H - wh));
			ftxMap->raise();
		}
		return;
	}
	int h = 0;
	if(bottom && bottom->isVisibleTo(ui.WdgGraph))
	{
		// at least 60 px, the panorama keeps at least 120 px
		h = qBound(60, bottomH, qMax(60, H - 120));
		bottom->setGeometry(0, H - h, W, h);
	}
	// v335: the dB scale beside the panorama, the whole height of the panorama; the panorama up
	// to its edge (v336: the scale at the right, as AetherSDR)
	pGl->setGeometry(0, 0, W - DbScale::WIDTH, H - h);
	dbScale->setGeometry(W - DbScale::WIDTH, 0, DbScale::WIDTH, H - h);
	// v356: the button row: centred over the dB strip, as far as it fits (AetherSDR place(): the
	// right gap half the strip less half the buttons, never below 0)
	if(panHeader)
	{
		const int contentW = panHeader->sizeHint().width();
		const int gap = qMax(0, DbScale::WIDTH/2 - (contentW + 1)/2);
		panHeader->setGeometry(W - contentW - gap, (DbScale::HEADER_H - BTN)/2, contentW, BTN);
		panHeader->raise();
	}
	// v372: the width group at the bottom right of the waterfall, its backdrop 1 px in from the
	// panorama's right edge and bottom (AetherSDR: the row 6 px from the dB strip and 4 px up)
	if(panZoomGroup)
	{
		panZoomGroup->adjustSize();
		const int gw = panZoomGroup->width(), gh = panZoomGroup->height();
		const int pw = pGl->width(), ph = pGl->height();
		panZoomGroup->setGeometry(pw - 1 - gw, ph - 1 - gh, gw, gh);
		panZoomGroup->setVisible(pw > gw + 20 && ph > gh + 60);
		panZoomGroup->raise();
	}
}

// v357: the window of the panorama popped out (AetherSDR PanFloatingWindow)
PanWindow::PanWindow(QWidget *keys)
    : QWidget(nullptr, Qt::Window), keyTarget(keys)
{
	setObjectName("panWindow");
	setAttribute(Qt::WA_StyledBackground, true);
	setMinimumSize(400, 250);
	setProperty("micronCaption", false);		// v358: Frameless without its caption strip; moved by
											// the place of the button row (WdgGraph, DbScale)
	QVBoxLayout *l = new QVBoxLayout(this);		// (Frameless: its top margin for the caption)
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(0);
	body = new QWidget(this);
	body->setObjectName("panWindowBody");
	l->addWidget(body, 1);
	QVBoxLayout *bl = new QVBoxLayout(body);
	bl->setContentsMargins(0, 0, 0, 0);
	bl->setSpacing(0);
}

void PanWindow::closeEvent(QCloseEvent *e)
{
	if(shuttingDown)
	{
		e->accept();
		return;
	}
	e->ignore();								// not closed: docked (AetherSDR)
	if(onClose)
		onClose();
}

// the hot keys of the main window work here too
void PanWindow::keyPressEvent(QKeyEvent *e)
{
	if(keyTarget)
		QCoreApplication::sendEvent(keyTarget, e);
	else
		QWidget::keyPressEvent(e);
}

void PanWindow::keyReleaseEvent(QKeyEvent *e)
{
	if(keyTarget)
		QCoreApplication::sendEvent(keyTarget, e);
	else
		QWidget::keyReleaseEvent(e);
}

#ifdef Q_OS_WIN
// without the system frame: the edges (6 px) size the window, as AetherSDR FramelessResizer
bool PanWindow::nativeEvent(const QByteArray &type, void *message, qintptr *result)
{
	MSG *m = static_cast<MSG *>(message);
	if(m->message == WM_NCHITTEST && windowFlags().testFlag(Qt::FramelessWindowHint)
	   && !isMaximized() && !isFullScreen())
	{
		const QPoint p = mapFromGlobal(QCursor::pos());
		const int b = 6;
		const bool left = p.x() < b, right = p.x() >= width() - b;
		const bool top = p.y() < b, bottom = p.y() >= height() - b;
		LRESULT hit = 0;
		if(top && left)				hit = HTTOPLEFT;
		else if(top && right)		hit = HTTOPRIGHT;
		else if(bottom && left)		hit = HTBOTTOMLEFT;
		else if(bottom && right)	hit = HTBOTTOMRIGHT;
		else if(left)				hit = HTLEFT;
		else if(right)				hit = HTRIGHT;
		else if(top)				hit = HTTOP;
		else if(bottom)				hit = HTBOTTOM;
		if(hit)
		{
			*result = hit;
			return true;
		}
	}
	return QWidget::nativeEvent(type, message, result);
}
#endif
