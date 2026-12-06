/*
 * SliderValueLabel - common behaviour of slider labels in MicronSDR:
 * while the mouse is over the slider or it is being moved, the label shows the slider
 * value instead of its name; afterwards the name comes back.
 *
 * For sliders drawn inverted (invertedAppearance) the shown number is reversed, so the
 * largest number is always at the right (top) end.
 *
 * Usage: attachSliderValueLabel(ui->slSomething, ui->labelSomething);
 */

#ifndef SLIDERVALUELABEL_H
#define SLIDERVALUELABEL_H

class QSlider;
class QLabel;
class QAbstractButton;
class QString;

// suffix: shown after the number (e.g. "%"); the label property "sliderPercent" = true: the value
// shown as % of the range of the slider
void attachSliderValueLabel(QSlider *slider, QLabel *label);
void attachSliderValueLabel(QSlider *slider, QLabel *label, const QString &suffix);
// the same with a button as the label (its text: the name / the value; size unchanged)
void attachSliderValueLabel(QSlider *slider, QAbstractButton *button);
void attachSliderValueLabel(QSlider *slider, QAbstractButton *button, const QString &suffix);

#endif // SLIDERVALUELABEL_H
