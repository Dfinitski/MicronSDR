/*
 * CwdPanel - the CW decoder panel at the bottom of the panorama (button CWD of the bottom bar),
 * the style of the CW messages panel, one row:
 *   [ the decoded text, scrolling ............ ][GGM|DFT|DeepCW v][AUTO][pitch][WPM][SQL/TRG n dB][level][CLR]
 *   - the decoder type (its menu): GGM - ggmorse (Goertzel, the tone by FFT, the speed by a cost
 *     function, 3 s window), DFT - DftCwDecoder (the tone mixed down, a 0.6 dot matched filter,
 *     an adaptive Schmitt trigger, AFC), DeepCW - the neural network of DeepCW (DeepCwDecoder;
 *     its last second shown grey, provisional);
 *   - AUTO: the tone is found by the decoder (GGM: 300 .. 1200 Hz; DFT: AFC from the CW pitch,
 *     +-200 Hz); off: the CW pitch of the main window (the tone of a CW signal tuned in CWU);
 *   - the level: GGM - SQL, the squelch after the decoder (the contrast of the tone needed, dB);
 *     DFT - TRG, the trigger of its key (how far above the noise the tone must rise, dB: its
 *     own squelch); DeepCW - none. The panel shows the contrast now, green above SQL;
 *   - CLR: the text cleared.
 * Settings: Options.ini, group CW_Decoder (Type, AutoPitch, Sql, Trg).
 */
#ifndef CWDPANEL_H
#define CWDPANEL_H

#include <QWidget>
#include <functional>

class QLineEdit;
class QPushButton;
class QLabel;
class QSpinBox;
class QToolButton;
class CwDecoder;   // (types: GGM = ggmorse, DFT, DeepCW)

class CwdPanel : public QWidget
{
    Q_OBJECT
public:
    CwdPanel(CwDecoder *dec, QWidget *parent = 0);
    void setOn(bool on);                    // shown and decoding
    void setCwPitch(int hz);                // the CW pitch of the main window

private slots:
    void onText(QString s);
    void onState(float pitchHz, float wpm, float contrastDb, bool open);

private:
    CwDecoder *dec;
    QLineEdit *leText;
    QPushButton *pbAuto, *pbClr;
    QToolButton *tbType;
    int type;                               // CwDecCore::GGM (shown as SQL) / DFT
    void setType(int t);
    QLabel *lbPitch, *lbWpm, *lbLevel;
    QSpinBox *sbSql;
    QString all, prov;                      // the final text, DeepCW: the provisional end
    bool deepOk = false;                    // the DeepCW files are there
    void showText();
    int cwPitch;
    int sqlGgm = 10, trgDft = 13;           // the level of GGM (squelch) and of DFT (trigger)
    void applyPitch();
    void save();
};

#endif // CWDPANEL_H
