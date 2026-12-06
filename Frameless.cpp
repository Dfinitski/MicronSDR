/*
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 *
 * Frameless - the windows without the system title bar (v316); see Frameless.h.
 */
#include "Frameless.h"
#include "Theme.h"
#include <QApplication>
#include <QWidget>
#include <QWindow>
#include <QDialog>
#include <QFileDialog>
#include <QColorDialog>
#include <QMessageBox>
#include <QLabel>
#include <QPushButton>
#include <QHBoxLayout>
#include <QLayout>
#include <QMouseEvent>
#include <QPointer>
#include <QElapsedTimer>
#include <QTimer>
#include <QScreen>
#include <QDebug>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {

const int kCaption = 26;                // the height of the caption strip, pixels

#ifdef Q_OS_WIN
// The native window: the caption and the sizing frame styles back on a frameless window (Qt
// answers WM_NCCALCSIZE of a frameless window with no non-client area), the frame extended by
// 1 px into the client area: the shadow; Windows 11: the rounded corners and the frame line in
// the colour of the theme. The dwmapi functions looked up at run time.
void nativeFrame(QWidget *w)
{
    const HWND h = reinterpret_cast<HWND>(w->winId());
    if(!h)
        return;
    const LONG_PTR style = GetWindowLongPtr(h, GWL_STYLE);
    const LONG_PTR want = style | WS_CAPTION | WS_THICKFRAME;
    if(style != want)
    {
        SetWindowLongPtr(h, GWL_STYLE, want);
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER
                     | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    qInfo("frameless: %s \"%s\" native style %08llx -> %08llx", w->metaObject()->className(),
          qPrintable(w->objectName()), (unsigned long long)style, (unsigned long long)GetWindowLongPtr(h, GWL_STYLE));
    struct Margins { int l, r, t, b; };
    typedef HRESULT (WINAPI *ExtendFn)(HWND, const Margins *);
    typedef HRESULT (WINAPI *AttrFn)(HWND, DWORD, LPCVOID, DWORD);
    static HMODULE m = LoadLibraryW(L"dwmapi.dll");
    static ExtendFn extend = m ? (ExtendFn)(void *)GetProcAddress(m, "DwmExtendFrameIntoClientArea") : nullptr;
    static AttrFn attr = m ? (AttrFn)(void *)GetProcAddress(m, "DwmSetWindowAttribute") : nullptr;
    if(extend)
    {
        const Margins mg = { 1, 1, 1, 1 };
        const HRESULT r = extend(h, &mg);
        if(FAILED(r))
            qWarning("frameless: DwmExtendFrameIntoClientArea failed %08lx", (unsigned long)r);
    }
    else
        qWarning("frameless: no dwmapi");
    if(attr)
    {
        const int round = 2;                                // DWMWCP_ROUND
        attr(h, 33, &round, sizeof(round));                 // DWMWA_WINDOW_CORNER_PREFERENCE
        const QColor c = Theme::qcolor("color.border");
        const COLORREF border = RGB(c.red(), c.green(), c.blue());
        attr(h, 34, &border, sizeof(border));               // DWMWA_BORDER_COLOR
    }
}
#else
void nativeFrame(QWidget *) {}
#endif

// the caption strip of a tool window: its title and a close button
class Caption : public QWidget
{
public:
    explicit Caption(QWidget *win) : QWidget(win), w(win)
    {
        setObjectName("framelessCaption");
        setAttribute(Qt::WA_StyledBackground, true);
        QHBoxLayout *l = new QHBoxLayout(this);
        l->setContentsMargins(8, 0, 4, 0);
        l->setSpacing(4);
        title = new QLabel(win->windowTitle(), this);
        title->setObjectName("framelessTitle");
        QPushButton *close = new QPushButton(QString::fromUtf8("×"), this);
        close->setObjectName("framelessClose");
        close->setFocusPolicy(Qt::NoFocus);
        close->setToolTip(QObject::tr("Close"));
        l->addWidget(title, 1);
        l->addWidget(close);
        QObject::connect(close, &QPushButton::clicked, win, &QWidget::close);
        place();
    }
    void place()
    {
        setGeometry(0, 0, w->width(), kCaption);
        raise();
    }
    void setTitle(const QString &t) { title->setText(t); }
protected:
    void mousePressEvent(QMouseEvent *e) override
    {
        if(e->button() == Qt::LeftButton && w->windowHandle())
        {
            w->windowHandle()->startSystemMove();
            e->accept();
            return;
        }
        QWidget::mousePressEvent(e);
    }
private:
    QWidget *w;
    QLabel *title;
};

// the events of a converted window
class Window : public QObject
{
public:
    Window(QWidget *win, Caption *cap) : QObject(win), w(win), caption(cap) { shown.start(); }
protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if(o != w)
            return false;
        switch(e->type())
        {
        case QEvent::Show:
            if(w->windowFlags().testFlag(Qt::FramelessWindowHint))  // not after probe() gave the frame back
                nativeFrame(w);                 // the native window exists, not shown yet
            if(caption)
                caption->place();
            shown.restart();
            painted = false;
            break;
        case QEvent::Paint:
            // the log (v322): a window that opens empty - painted at all, and when
            if(!painted)
            {
                painted = true;
                qInfo("frameless: %s \"%s\" first painted %lld ms after its Show, %dx%d", w->metaObject()->className(),
                      qPrintable(w->objectName()), (long long)shown.elapsed(), w->width(), w->height());
            }
            break;
        case QEvent::Resize:
            if(caption)
                caption->place();
            break;
        case QEvent::WindowTitleChange:
            if(caption)
                caption->setTitle(w->windowTitle());
            break;
        case QEvent::MouseButtonPress:
        {
            // a press no child took (an empty place, a label): the window moves
            QMouseEvent *me = static_cast<QMouseEvent *>(e);
            if(me->button() == Qt::LeftButton && w->windowHandle())
            {
                w->windowHandle()->startSystemMove();
                return true;
            }
            break;
        }
        default:
            break;
        }
        return false;
    }
private:
    QWidget *w;
    QPointer<Caption> caption;
    QElapsedTimer shown;
    bool painted = false;
};

bool eligible(QWidget *w)
{
    if(!w || !w->isWindow() || w->property("micronFramelessDone").toBool())
        return false;
    const QVariant opt = w->property("micronFrameless");
    if(opt.isValid() && !opt.toBool())
        return false;
    const Qt::WindowType t = w->windowType();
    if(t != Qt::Window && t != Qt::Dialog && t != Qt::Tool)
        return false;
    const Qt::WindowFlags f = w->windowFlags();
    if(f.testFlag(Qt::ExpandedClientAreaHint))          // the main window: a frame of its own
        return false;
    if(qobject_cast<QFileDialog *>(w) || qobject_cast<QColorDialog *>(w))
        return false;
    if(w->inherits("QComboBoxPrivateContainer"))
        return false;
    if(w->objectName() == QLatin1String("S_MeterClass"))  // the compact S-meter: a look of its own
        return false;
    return true;
}

class Guard : public QObject
{
public:
    using QObject::QObject;
protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        // the Show event comes before the native window is shown (QWidgetPrivate::show_helper):
        // a widget only shown as a window is converted, never one that is a window for a while
        // before it goes into a layout
        if(e->type() == QEvent::Show && o->isWidgetType())
        {
            QWidget *w = static_cast<QWidget *>(o);
            if(eligible(w))
                Frameless::apply(w);
        }
        return false;
    }
};

bool g_enabled = false;

// the log of one window (probe): its first paint after the show, its state 1.5 s later
class Probe : public QObject
{
public:
    explicit Probe(QWidget *win) : QObject(win), w(win) { w->installEventFilter(this); }
    void arm()
    {
        painted = false;
        shown.start();
        QTimer::singleShot(1500, this, [this]{ check(); });
    }
protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if(o == w && e->type() == QEvent::Paint && !painted && shown.isValid())
        {
            painted = true;
            qInfo("window: %s \"%s\" painted %lld ms after its show", w->metaObject()->className(),
                  qPrintable(w->objectName()), (long long)shown.elapsed());
        }
        return false;
    }
private:
    void check()
    {
        const char *cls = w->metaObject()->className();
        const QByteArray name = w->objectName().toUtf8();
        QWindow *h = w->windowHandle();
        QScreen *sc = w->screen();
        qInfo("window: %s \"%s\" after 1.5 s: painted %d visible %d exposed %d active %d frameless %d at %d,%d %dx%d"
              " screen %s %dx%d dpr %.2f", cls, name.constData(), painted ? 1 : 0, w->isVisible() ? 1 : 0,
              h && h->isExposed() ? 1 : 0, w->isActiveWindow() ? 1 : 0,
              w->windowFlags().testFlag(Qt::FramelessWindowHint) ? 1 : 0, w->x(), w->y(), w->width(), w->height(),
              sc ? qPrintable(sc->name()) : "-", sc ? sc->geometry().width() : 0, sc ? sc->geometry().height() : 0,
              sc ? sc->devicePixelRatio() : 0.0);
#ifdef Q_OS_WIN
        if(w->testAttribute(Qt::WA_WState_Created))
        {
            const HWND hw = reinterpret_cast<HWND>(w->winId());
            RECT wr = {}, cr = {};
            GetWindowRect(hw, &wr);
            GetClientRect(hw, &cr);
            qInfo("window: %s \"%s\" native: visible %d iconic %d style %08llx ex %08llx window %ld,%ld %ldx%ld client %ldx%ld",
                  cls, name.constData(), IsWindowVisible(hw) ? 1 : 0, IsIconic(hw) ? 1 : 0,
                  (unsigned long long)GetWindowLongPtr(hw, GWL_STYLE), (unsigned long long)GetWindowLongPtr(hw, GWL_EXSTYLE),
                  wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top, cr.right - cr.left, cr.bottom - cr.top);
        }
#endif
        // not painted: the system frame back (once), the window shown again
        if(!painted && w->isVisible() && !fellBack && w->windowFlags().testFlag(Qt::FramelessWindowHint))
        {
            fellBack = true;
            qWarning("window: %s \"%s\" not painted: the system frame back", cls, name.constData());
            const QPoint pos = w->pos();
            w->setWindowFlags(w->windowFlags() & ~Qt::FramelessWindowHint);   // re-creates the window, hides it
            w->move(pos);
            arm();
            w->show();
            w->activateWindow();
        }
    }
    QWidget *w;
    QElapsedTimer shown;
    bool painted = false;
    bool fellBack = false;
};

} // namespace

bool Frameless::enabled()
{
    return g_enabled;
}

void Frameless::probe(QWidget *w)
{
    if(!w || w->isVisible())
        return;                                 // shown already: nothing new to paint
    Probe *p = nullptr;
    for(QObject *c : w->children())
        if((p = dynamic_cast<Probe *>(c)))
            break;
    if(!p)
        p = new Probe(w);
    p->arm();
}

void Frameless::apply(QWidget *w)
{
    if(!eligible(w))
        return;
    w->setProperty("micronFramelessDone", true);
    qInfo("frameless: %s \"%s\" converted (%s)", w->metaObject()->className(), qPrintable(w->objectName()),
          qobject_cast<QDialog *>(w) ? "dialog" : "window");
    // v330: what a message box says (the log showed only that one was shown)
    if(QMessageBox *mb = qobject_cast<QMessageBox *>(w))
        qInfo().noquote() << "frameless: message box:" << mb->windowTitle() << "|" << QString(mb->text()).replace('\n', ' ')
                          << (mb->informativeText().isEmpty() ? QString() : "| " + QString(mb->informativeText()).replace('\n', ' '));
    // the flag without re-creating the window (setWindowFlags would hide it, and end the event
    // loop of a dialog in exec)
    const Qt::WindowFlags f = w->windowFlags() | Qt::FramelessWindowHint;
    w->overrideWindowFlags(f);
    if(w->windowHandle())
        w->windowHandle()->setFlags(f);
    // the caption strip: the windows that are not dialogs (a dialog closes with its buttons, Esc)
    Caption *cap = nullptr;
    const QVariant capOpt = w->property("micronCaption");
    if(!qobject_cast<QDialog *>(w) && !(capOpt.isValid() && !capOpt.toBool()))
    {
        // the room for it: the top margin of the layout, or the children moved down
        if(QLayout *l = w->layout())
        {
            QMargins m = l->contentsMargins();
            m.setTop(m.top() + kCaption);
            l->setContentsMargins(m);
        }
        else
        {
            // v352: the space under the lowest child kept (the Add station window: its Save
            // button ended at the window's bottom edge, cut off)
            int bottom0 = 0;
            for(QWidget *c : w->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
                if(!c->isWindow() && !c->isHidden())
                    bottom0 = qMax(bottom0, c->geometry().bottom() + 1);
            const int gap = qBound(0, w->height() - bottom0, 40);
            for(QWidget *c : w->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
                if(!c->isWindow())
                    c->move(c->x(), c->y() + kCaption);
            // a fixed height grows by the strip; any other only as far as the children need (a
            // size the window restores from its settings does not grow at every start)
            const int minH = w->minimumHeight(), maxH = w->maximumHeight();
            if(maxH < QWIDGETSIZE_MAX)
                w->setMaximumHeight(maxH + kCaption);
            if(minH > 0)
                w->setMinimumHeight(minH + kCaption);
            int need = 0;
            for(QWidget *c : w->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
                if(!c->isWindow() && !c->isHidden())
                    need = qMax(need, c->geometry().bottom() + 1);
            need += qMax(gap, 6);               // v352: the space under them, at least 6 px
            if(maxH < QWIDGETSIZE_MAX)
                need = qMax(need, maxH + kCaption);
            if(w->maximumHeight() < need)
                w->setMaximumHeight(need);      // a fixed height: the space under them too (v352)
            if(w->height() < need)
                w->resize(w->width(), need);
        }
        cap = new Caption(w);
        cap->show();                            // made in the Show of its window: after its children were shown
    }
    w->installEventFilter(new Window(w, cap));
    if(w->testAttribute(Qt::WA_WState_Created))
        nativeFrame(w);                         // converted at its Show: the native window exists
}

void Frameless::install(QApplication *app)
{
    g_enabled = true;
    app->installEventFilter(new Guard(app));
}
