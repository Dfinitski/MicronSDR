/*
 * RtdPanel - the RTTY decoder panel at the bottom of the panorama (button RTD of the bottom bar),
 * the look of the CW decoder panel, one row:
 *   [ the decoded text, scrolling ............ ][DeepRTTY v][centre Hz][REV][level][CLR]
 *   - DeepRTTY: the neural network of DeepRTTY (45.45 baud, 170 Hz shift); its menu: USOS
 *     (letters again after a space); its last second shown grey (provisional);
 *   - the centre: the middle between mark and space, audio Hz (typed, or a click on the
 *     panorama); there is no automatic search;
 *   - REV: mark and space swapped (on top of the sideband: in USB / DIGU the mark is the higher
 *     audio tone, in LSB / DIGL the lower - the program takes it from the mode);
 *   - the level (as the CW decoder): the contrast of the mark and the space, dB (green: a signal);
 *   - CLR: the text cleared.
 *   - the receiver filter (the DeepRTTY menu: 300 / 500 / 1000 Hz, or not touched): while RTD is
 *     on the receiver is in DIGU with that filter around the centre (the main window does it -
 *     filterChanged()); one signal in it, the AGC not pulled by the others. The centre typed
 *     moves the filter; RTD off: the mode and the filter back.
 * Settings: Options.ini, group RTTY_Decoder (CentreSet, Rev, Usos, FilterWidth).
 */
#ifndef RTDPANEL_H
#define RTDPANEL_H

#include <QWidget>

class QLineEdit;
class QPushButton;
class QLabel;
class QSpinBox;
class QToolButton;
class QAction;
class QMenu;
class RttyDecoder;

class RtdPanel : public QWidget
{
    Q_OBJECT
public:
    RtdPanel(RttyDecoder *dec, QWidget *parent = 0);
    void setOn(bool on);                    // shown and decoding
    void setSideband(bool usb);             // the mode of the receiver: USB-like (mark higher)
    int  filterWidth() const { return filterW; }    // 0: the receiver filter not touched
    int  filterCentre() const { return filterC; }

signals:
    void filterChanged(int centreHz, int widthHz);  // the receiver filter wanted (width 0: none)

private slots:
    void onText(QString s);
    void onState(float centreHz, float levelDb);

private:
    RttyDecoder *dec;
    QLineEdit *leText;
    QToolButton *tbType;
    QAction *aUsos;
    QMenu *filterMenu;
    QPushButton *pbRev, *pbClr;
    QSpinBox *sbCentre;
    QLabel *lbLevel;
    QString all, prov;
    bool usb = true;
    bool modelOk = false;
    int filterW = 500, filterC = 2210;
    bool on = false;
    void applyFilter();
    void showText();
    void applyInvert();
    void save();
};

#endif // RTDPANEL_H
