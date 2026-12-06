/*
 * SliderValueLabel - see SliderValueLabel.h
 */

#include "SliderValueLabel.h"

#include <QSlider>
#include <QLabel>
#include <QAbstractButton>
#include <QTimer>
#include <QEvent>
#include <QFontMetrics>
#include <functional>
#include <QTextDocumentFragment>
#include <QTextDocument>
#include <QVariant>

namespace
{
    // Mouse enter / leave on a widget -> callback(true / false)
    class HoverFilter : public QObject
    {
    public:
        HoverFilter(QObject *parent, std::function<void(bool)> cb) : QObject(parent), callback(cb) {}
    protected:
        bool eventFilter(QObject *, QEvent *e) override
        {
            if (e->type() == QEvent::Enter)
                callback(true);
            else if (e->type() == QEvent::Leave)
                callback(false);
            return false;
        }
    private:
        std::function<void(bool)> callback;
    };
}

void attachSliderValueLabel(QSlider *sl, QLabel *lb)
{
    attachSliderValueLabel(sl, lb, QString());
}

void attachSliderValueLabel(QSlider *sl, QLabel *lb, const QString &suffix)
{
    if (!sl || !lb)
        return;

    const QString name = lb->text();

    // Fixed width = the name or the widest number of the range: nothing moves when the text changes
    QFontMetrics fm(lb->font());
    int chars = qMax(QString::number(sl->minimum()).size(), QString::number(sl->maximum()).size());
    // a rich-text label (HTML): its visible text counts, not the markup
    const QString shown = Qt::mightBeRichText(name) ? QTextDocumentFragment::fromHtml(name).toPlainText() : name;
    int w = qMax(fm.horizontalAdvance(shown), fm.horizontalAdvance(QString(chars, QLatin1Char('8')) + suffix)) + 4;
    lb->setMinimumWidth(w);
    lb->setAlignment(Qt::AlignCenter);

    QTimer *tm = new QTimer(lb);
    tm->setSingleShot(true);
    // the name: as at the start, or the one set later in the property "sliderName" (a label that
    // names one of two values, e.g. Drive / Tone)
    QObject::connect(tm, &QTimer::timeout, lb, [lb, name]() {
        const QVariant v = lb->property("sliderName");
        lb->setText(v.isValid() ? v.toString() : name);
    });

    // the value: plain, or in the format of the property "sliderFormat" (rich text with %1, e.g.
    // a colour for the second value of a two-value slider)
    auto showValue = [sl, lb, tm, suffix]() {
        int v = sl->invertedAppearance() ? sl->maximum() + sl->minimum() - sl->value() : sl->value();
        // the property "sliderPercent" (true) on the label: the value as % of the range of the slider
        if(lb->property("sliderPercent").toBool() && sl->maximum() > sl->minimum())
            v = qRound(100.0 * (v - sl->minimum()) / (sl->maximum() - sl->minimum()));
        const QString t = QString::number(v) + suffix;
        const QVariant f = lb->property("sliderFormat");
        lb->setText(f.isValid() && !f.toString().isEmpty() ? f.toString().arg(t) : t);
        tm->stop();
    };
    auto maybeRestore = [sl, tm](int ms) {
        if (!sl->isSliderDown() && !sl->underMouse())
            tm->start(ms);
    };

    QObject::connect(sl, &QSlider::valueChanged, lb, [showValue, maybeRestore]() { showValue(); maybeRestore(1500); });
    QObject::connect(sl, &QSlider::sliderPressed, lb, showValue);
    QObject::connect(sl, &QSlider::sliderReleased, lb, [maybeRestore]() { maybeRestore(500); });
    sl->installEventFilter(new HoverFilter(sl, [showValue, maybeRestore](bool enter) {
        if (enter)
            showValue();
        else
            maybeRestore(500);
    }));
}

void attachSliderValueLabel(QSlider *sl, QAbstractButton *bt)
{
    attachSliderValueLabel(sl, bt, QString());
}

void attachSliderValueLabel(QSlider *sl, QAbstractButton *bt, const QString &suffix)
{
    if (!sl || !bt)
        return;
    const QString name = bt->text();

    QTimer *tm = new QTimer(bt);
    tm->setSingleShot(true);
    QObject::connect(tm, &QTimer::timeout, bt, [bt, name]() { bt->setText(name); });

    auto showValue = [sl, bt, tm, suffix]() {
        int v = sl->invertedAppearance() ? sl->maximum() + sl->minimum() - sl->value() : sl->value();
        bt->setText(QString::number(v) + suffix);
        tm->stop();
    };
    auto maybeRestore = [sl, tm](int ms) {
        if (!sl->isSliderDown() && !sl->underMouse())
            tm->start(ms);
    };

    QObject::connect(sl, &QSlider::valueChanged, bt, [showValue, maybeRestore]() { showValue(); maybeRestore(1500); });
    QObject::connect(sl, &QSlider::sliderPressed, bt, showValue);
    QObject::connect(sl, &QSlider::sliderReleased, bt, [maybeRestore]() { maybeRestore(500); });
    sl->installEventFilter(new HoverFilter(sl, [showValue, maybeRestore](bool enter) {
        if (enter)
            showValue();
        else
            maybeRestore(500);
    }));
}
