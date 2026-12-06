/*
 * This file is part of MicronSDR, a modified version of ExpertSDR
 *
 * MicronSDR is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 *
 * 3D panorama ("3D waterfall history") after deskHPSDR (waterfall.c, DL1BZ):
 * the upper part of the waterfall area shows the spectrum history as a terrain that recedes
 * upwards in perspective - the newest spectrum at the front with full width, older ones
 * shrinking towards the centre (the oldest keeps 82 % of the width), 80 captured spectra at
 * 16 per second (5 s), interpolated depth steps between them, smoothed along the time axis,
 * coloured with the waterfall palette and levels, older parts dimmed, the newest spectrum
 * as a solid front face.
 *
 * Differences to deskHPSDR: the history is kept in absolute frequencies (every row with its
 * frequency range, as the waterfall of MicronSDR), so retuning, panning and zooming move the
 * history instead of clearing it; the number of depth steps between two spectra follows the
 * pixel height (one per pixel row, 2..10) - the same picture with less work.
 *
 * The picture is made in a worker thread (as in deskHPSDR) and shown as one texture.
 */

#ifndef PAN3D_H
#define PAN3D_H

#include <QThread>
#include <QMutex>
#include <QWaitCondition>
#include <QElapsedTimer>
#include <vector>

class Pan3D : public QThread
{
public:
    enum { DEPTH = 80 };            // captured spectra in the history
    enum { LUT_N = 1024 };          // colour table of the waterfall (Panarama::wfLut)
    static constexpr double TARGET_HZ = 16.0;   // capture rate

    struct View
    {
        int    w, h;                // picture size, pixels
        double f0, f1;              // frequencies of the left and right edges of the screen
        float  low, high;           // waterfall levels: black .. top colour (also the height)
        unsigned char lut[LUT_N][3];
    };

    Pan3D();
    ~Pan3D();

    void clear();                   // forget the history (switched on)
    // One waterfall line: dataN values for [F0, F1], then stripN values of synthetic noise
    // that fill everything outside (the same line the waterfall gets)
    void addRow(const float *db, int dataN, int stripN, double F0, double F1);
    // Called on every redraw: a new picture is made when something changed
    void setView(const View &v);
    // The newest picture (RGBA, top row first), if there is one not taken yet
    bool takeImage(std::vector<unsigned char> &img, int &w, int &h);

    // Make one picture now (also used by the worker): rows[0] = newest, screen columns
    static void renderTerrain(unsigned char *rgba, int w, int h,
                              const std::vector<std::vector<float> > &rows,
                              float low, float high, const unsigned char lut[LUT_N][3]);

protected:
    void run() override;

private:
    struct Row
    {
        std::vector<float> db;
        int    dataN, stripN;
        double F0, F1;
    };
    static void resampleRow(const Row &r, float *out, int w, double f0, double f1);

    QMutex mx;
    QWaitCondition cv;
    bool   stopReq;
    bool   dirty;                   // a new picture is wanted
    std::vector<Row> rows;          // ring
    int    head, count;
    View   view;
    bool   viewValid;
    std::vector<unsigned char> out; // newest picture
    int    outW, outH;
    bool   outNew;
};

#endif // PAN3D_H
