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
 * NrSettings - the noise reduction of the receiver (the NR button), after AetherSDR (GPL v3):
 * three methods, top to bottom in the menu of the NR button:
 *   NNR   - the neural NR of WDSP 2.10 (NR0V): mask floor (as a strength 0 .. 100), the model
 *           (Standard / Premium) and the tuning WDSP does not document (alpha, knee, tau, max
 *           gain, gain smoothing); ranges and defaults as AetherSDR's NnrControls.h;
 *   DFNNR - DeepFilterNet3 (deepfilter.dll, Apache-2.0 / MIT): attenuation limit, post filter;
 *   NR2   - the spectral NR of WDSP (EMNR) as Thetis / AetherSDR's ANAN branch: gain method,
 *           noise estimation, AE filter, noise fill (post2); v386: the mask - Reduction,
 *           Naturalness, Smoothing, Voice Threshold (AetherSDR's WDSP patches 34 / 35).
 * The settings are global (not per band / mode): Options.ini, group [NR].
 */
#ifndef NRSETTINGS_H
#define NRSETTINGS_H

#include <QSettings>
#include <QString>
#include <algorithm>
#include <cmath>

struct NrParams
{
    enum Method { Nnr = 0, Dfnr = 1, Nr2 = 2 };       // = QRxChain::NrType, the menu order

    // NNR (AetherSDR NnrSettings / NnrControls.h)
    int    nnrStrength = 38;        // 0 .. 100 -> mask floor -10 .. -50 dB (38: -25 dB, WDSP)
    int    nnrModel = 1;            // 0 Standard (small), 1 Premium (large)
    double nnrAlpha = 1.0;          // 0 .. 4 (1: off)
    double nnrKnee = 10.0;          // 0 .. 40 dB
    double nnrTau = 2.0;            // 0.05 .. 30 s
    double nnrMaxGain = 12.0;       // 0 .. 24 dB
    double nnrAttackMs = 0.0;       // 0 .. 500 ms (0 / 0: no smoothing)
    double nnrReleaseMs = 0.0;      // 0 .. 500 ms
    // DFNNR (AetherSDR DfnrAttenLimit / DfnrPostFilterBeta)
    double dfnrAttenDb = 100.0;     // 0 .. 100 dB (0: passes everything, 100: the most removal)
    double dfnrBeta = 0.0;          // 0 .. 0.30 (0: no post filter)
    // NR2 (AetherSDR Nr2SettingsModel, the WDSP part)
    int    nr2Gain = 2;             // 0 Linear, 1 Log, 2 Gamma, 3 Trained
    int    nr2Npe = 0;              // 0 OSMS, 1 MMSE, 2 NSTAT
    bool   nr2Ae = true;            // AE filter (artifact elimination)
    bool   nr2Fill = false;         // noise fill (WDSP post2)
    double nr2FillLevel = 0.15;     // 0 .. 1
    double nr2FillFactor = 0.15;    // 0 .. 1 (0: the removed noise, 1: white noise)
    double nr2FillTaperHz = 2871.0; // 300 .. 6000 Hz: the fill band; the audio above is removed
    double nr2FillDecayS = 5.0;     // the level tracking of the fill, s
    // NR2 mask (v386, AetherSDR Nr2SettingsModel / its WDSP patches 34 / 35)
    double nr2Reduction = 1.00;     // 0.50 .. 2.00: the ceiling of the mask (gmax)
    double nr2Naturalness = 0.00;   // 0 .. 0.15: the floor of the mask
    double nr2Smoothing = 0.85;     // 0.50 .. 0.98: per frame of 256 samples at 24 kHz
    double nr2Threshold = 0.20;     // 0.05 .. 0.50: the speech-presence threshold (q)

    // NR2: the smoothing as the time constant WDSP takes (AetherSDR MainWindow, build 984)
    double nr2SmoothTauS() const
    {
        return (nr2Smoothing > 0.0 && nr2Smoothing < 1.0)
            ? -(256.0 / 24000.0) / std::log(nr2Smoothing) : 0.0;
    }

    // NNR: the mask floor of the strength (AetherSDR maskFloorForStrength)
    double nnrFloorDb() const { return -10.0 - 40.0 * nnrStrength / 100.0; }

    static int strengthForFloor(double floorDb)
    {
        return std::clamp((int)((-10.0 - floorDb) * 100.0 / 40.0 + 0.5), 0, 100);
    }

    static const char *methodName(int m)
    {
        return m == Dfnr ? "DFNNR" : m == Nr2 ? "NR2" : "NNR";
    }

    bool operator==(const NrParams &o) const
    {
        return nnrStrength == o.nnrStrength && nnrModel == o.nnrModel && nnrAlpha == o.nnrAlpha &&
               nnrKnee == o.nnrKnee && nnrTau == o.nnrTau && nnrMaxGain == o.nnrMaxGain &&
               nnrAttackMs == o.nnrAttackMs && nnrReleaseMs == o.nnrReleaseMs &&
               dfnrAttenDb == o.dfnrAttenDb && dfnrBeta == o.dfnrBeta &&
               nr2Gain == o.nr2Gain && nr2Npe == o.nr2Npe && nr2Ae == o.nr2Ae &&
               nr2Fill == o.nr2Fill && nr2FillLevel == o.nr2FillLevel &&
               nr2FillFactor == o.nr2FillFactor && nr2FillTaperHz == o.nr2FillTaperHz &&
               nr2FillDecayS == o.nr2FillDecayS && nr2Reduction == o.nr2Reduction &&
               nr2Naturalness == o.nr2Naturalness && nr2Smoothing == o.nr2Smoothing &&
               nr2Threshold == o.nr2Threshold;
    }
    bool operator!=(const NrParams &o) const { return !(*this == o); }

    void clamp()
    {
        nnrStrength = std::clamp(nnrStrength, 0, 100);
        nnrModel = std::clamp(nnrModel, 0, 1);
        nnrAlpha = std::clamp(nnrAlpha, 0.0, 4.0);
        nnrKnee = std::clamp(nnrKnee, 0.0, 40.0);
        nnrTau = std::clamp(nnrTau, 0.05, 30.0);
        nnrMaxGain = std::clamp(nnrMaxGain, 0.0, 24.0);
        nnrAttackMs = std::clamp(nnrAttackMs, 0.0, 500.0);
        nnrReleaseMs = std::clamp(nnrReleaseMs, 0.0, 500.0);
        dfnrAttenDb = std::clamp(dfnrAttenDb, 0.0, 100.0);
        dfnrBeta = std::clamp(dfnrBeta, 0.0, 0.30);
        nr2Gain = std::clamp(nr2Gain, 0, 3);
        nr2Npe = std::clamp(nr2Npe, 0, 2);
        nr2FillLevel = std::clamp(nr2FillLevel, 0.0, 1.0);
        nr2FillFactor = std::clamp(nr2FillFactor, 0.0, 1.0);
        nr2FillTaperHz = std::clamp(nr2FillTaperHz, 300.0, 6000.0);
        nr2FillDecayS = std::clamp(nr2FillDecayS, 0.1, 30.0);
        nr2Reduction = std::clamp(nr2Reduction, 0.50, 2.00);
        nr2Naturalness = std::clamp(nr2Naturalness, 0.0, 0.15);
        nr2Smoothing = std::clamp(nr2Smoothing, 0.50, 0.98);
        nr2Threshold = std::clamp(nr2Threshold, 0.05, 0.50);
    }

    // one method back to its defaults
    void resetMethod(int m)
    {
        const NrParams d;
        if(m == Nnr)
        {
            nnrStrength = d.nnrStrength; nnrModel = d.nnrModel; nnrAlpha = d.nnrAlpha;
            nnrKnee = d.nnrKnee; nnrTau = d.nnrTau; nnrMaxGain = d.nnrMaxGain;
            nnrAttackMs = d.nnrAttackMs; nnrReleaseMs = d.nnrReleaseMs;
        }
        else if(m == Dfnr)
        {
            dfnrAttenDb = d.dfnrAttenDb; dfnrBeta = d.dfnrBeta;
        }
        else
        {
            nr2Gain = d.nr2Gain; nr2Npe = d.nr2Npe; nr2Ae = d.nr2Ae; nr2Fill = d.nr2Fill;
            nr2FillLevel = d.nr2FillLevel; nr2FillFactor = d.nr2FillFactor;
            nr2FillTaperHz = d.nr2FillTaperHz; nr2FillDecayS = d.nr2FillDecayS;
            nr2Reduction = d.nr2Reduction; nr2Naturalness = d.nr2Naturalness;
            nr2Smoothing = d.nr2Smoothing; nr2Threshold = d.nr2Threshold;
        }
    }

    // Options.ini [NR] (s at its root); the NNR floor of the versions before v385
    // ([OptionsWindow] Rx_NnrFloor) becomes the strength
    void load(QSettings &s)
    {
        const NrParams d;
        int legacyStrength = d.nnrStrength;
        if(s.contains("OptionsWindow/Rx_NnrFloor"))
            legacyStrength = strengthForFloor(s.value("OptionsWindow/Rx_NnrFloor", -25).toDouble());
        s.beginGroup("NR");
        nnrStrength = s.value("NnrStrength", legacyStrength).toInt();
        nnrModel = s.value("NnrModel", d.nnrModel).toInt();
        nnrAlpha = s.value("NnrAlpha", d.nnrAlpha).toDouble();
        nnrKnee = s.value("NnrKnee", d.nnrKnee).toDouble();
        nnrTau = s.value("NnrTau", d.nnrTau).toDouble();
        nnrMaxGain = s.value("NnrMaxGain", d.nnrMaxGain).toDouble();
        nnrAttackMs = s.value("NnrAttackMs", d.nnrAttackMs).toDouble();
        nnrReleaseMs = s.value("NnrReleaseMs", d.nnrReleaseMs).toDouble();
        dfnrAttenDb = s.value("DfnrAttenDb", d.dfnrAttenDb).toDouble();
        dfnrBeta = s.value("DfnrBeta", d.dfnrBeta).toDouble();
        nr2Gain = s.value("Nr2Gain", d.nr2Gain).toInt();
        nr2Npe = s.value("Nr2Npe", d.nr2Npe).toInt();
        nr2Ae = s.value("Nr2Ae", d.nr2Ae).toBool();
        nr2Fill = s.value("Nr2Fill", d.nr2Fill).toBool();
        nr2FillLevel = s.value("Nr2FillLevel", d.nr2FillLevel).toDouble();
        nr2FillFactor = s.value("Nr2FillFactor", d.nr2FillFactor).toDouble();
        nr2FillTaperHz = s.value("Nr2FillTaperHz", d.nr2FillTaperHz).toDouble();
        nr2FillDecayS = s.value("Nr2FillDecayS", d.nr2FillDecayS).toDouble();
        nr2Reduction = s.value("Nr2Reduction", d.nr2Reduction).toDouble();
        nr2Naturalness = s.value("Nr2Naturalness", d.nr2Naturalness).toDouble();
        nr2Smoothing = s.value("Nr2Smoothing", d.nr2Smoothing).toDouble();
        nr2Threshold = s.value("Nr2Threshold", d.nr2Threshold).toDouble();
        s.endGroup();
        clamp();
    }

    void save(QSettings &s) const
    {
        s.beginGroup("NR");
        s.setValue("NnrStrength", nnrStrength);
        s.setValue("NnrModel", nnrModel);
        s.setValue("NnrAlpha", nnrAlpha);
        s.setValue("NnrKnee", nnrKnee);
        s.setValue("NnrTau", nnrTau);
        s.setValue("NnrMaxGain", nnrMaxGain);
        s.setValue("NnrAttackMs", nnrAttackMs);
        s.setValue("NnrReleaseMs", nnrReleaseMs);
        s.setValue("DfnrAttenDb", dfnrAttenDb);
        s.setValue("DfnrBeta", dfnrBeta);
        s.setValue("Nr2Gain", nr2Gain);
        s.setValue("Nr2Npe", nr2Npe);
        s.setValue("Nr2Ae", nr2Ae);
        s.setValue("Nr2Fill", nr2Fill);
        s.setValue("Nr2FillLevel", nr2FillLevel);
        s.setValue("Nr2FillFactor", nr2FillFactor);
        s.setValue("Nr2FillTaperHz", nr2FillTaperHz);
        s.setValue("Nr2FillDecayS", nr2FillDecayS);
        s.setValue("Nr2Reduction", nr2Reduction);
        s.setValue("Nr2Naturalness", nr2Naturalness);
        s.setValue("Nr2Smoothing", nr2Smoothing);
        s.setValue("Nr2Threshold", nr2Threshold);
        s.endGroup();
    }

    // the chosen method (the menu of the NR button), global as the settings
    static int loadMethod(QSettings &s)
    {
        const QString m = s.value("NR/Method", "NNR").toString();
        return m == "DFNNR" ? Dfnr : m == "NR2" ? Nr2 : Nnr;
    }
    static void saveMethod(QSettings &s, int m)
    {
        s.setValue("NR/Method", QString(methodName(m)));
    }
};

#endif
