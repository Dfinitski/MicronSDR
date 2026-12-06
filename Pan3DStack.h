/*
 * This file is part of MicronSDR, a modified version of ExpertSDR
 *
 * MicronSDR is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 *
 * 3D panorama, "stacked spectra" style - after the 3DSS view of AetherSDR (DssRenderer,
 * dss_mesh.vert / dss_mesh.frag, GPL v3): the last 96 spectra drawn back to front as a
 * receding trapezoid, the newest one full width at the front; every spectrum is a curtain
 * filled down to its own base line (the nearer ones hide the farther ones) with a thin light
 * line along its crest.
 *
 *   - perspective: the back row has 60 % of the width and its base line is 58 % of the height
 *     higher; the crest height shrinks with the width (the far ridges are lower);
 *   - height: strength = (dB - floor) / range, drawn as strength^0.7 (the noise band lifted);
 *   - colour: the waterfall palette on its own aperture (floor .. floor + 45 dB at most),
 *     shaped by "3D gain" (a gamma 4^((50 - gain) / 50): 100 = colour from the noise up,
 *     0 = colour only on the strongest peaks); the foot of a curtain has the colour of 60 % of
 *     its strength; the colours fade into the background with the depth (16 %);
 *   - every spectrum is cleaned before it is stored: a median of the last three (impulsive
 *     interference), 1/4-1/2-1/4 along the frequency and 60 % new / 40 % previous in time
 *     (only while the frequency range of the rows stays the same);
 *   - the rows move to the back continuously between two captures (no steps);
 *   - the floor follows the noise slowly (4 % a capture, at once after a jump of 18 dB);
 *     "3D floor" moves it (dB);
 *   - "3D span": the rows cover up to 1/0.6 of the screen width, so the near rows run off both
 *     edges and the empty triangles beside the receding surface close (outside the received
 *     range: the noise strip of the line, as the waterfall).
 *
 * Unlike AetherSDR every row keeps its own frequency range (as the waterfall of MicronSDR), so
 * retuning, panning and zooming move the history instead of clearing it.
 *
 * This class only keeps the rows and makes the geometry (pixels of the 3D area, colours); the
 * panorama draws it with OpenGL (Panarama::drawPan3DStack).
 */

#ifndef PAN3DSTACK_H
#define PAN3DSTACK_H

#include <vector>
#include <cstdint>

class Pan3DStack
{
public:
    enum { ROWS = 96 };                     // the depth of the picture
    enum { MAX_BINS = 4096 };               // bins kept of a row (its own resolution)
    static constexpr double TARGET_HZ = 16.0;   // capture rate

    // the geometry of AetherSDR (DssRenderer.h)
    static constexpr float BACK_WIDTH  = 0.60f;  // back row width / front
    static constexpr float DEPTH_SPAN  = 0.58f;  // base line rise to the back (of the height)
    static constexpr float FRONT_RIDGE = 0.46f;  // front crest height (of the height)
    static constexpr float HAZE        = 0.16f;  // fade into the background with the depth
    static constexpr float COLOR_SPAN  = 45.0f;  // the colour aperture, dB at most
    static constexpr float Z_CURVE     = 0.70f;  // height = strength^Z_CURVE

    struct Params
    {
        int    w, h;                // the 3D area, pixels
        double f0, f1;              // frequencies of the left and right screen edges
        float  rangeDb;             // dB from the floor to a full crest
        float  floorOffsetDb;       // "3D floor": added to the noise floor
        int    gain;                // "3D gain" 0..100
        int    spanPct;             // "3D span" 0..100
        double phase;               // 0..1: how far the rows have moved since the last capture
        const unsigned char (*lut)[3];
        int    lutN;
        int    lutToken;            // changes with the palette (the colours are cached)
        float  bg[3];               // background 0..1
    };

    // One row of the geometry: a curtain (triangle strip: crest, foot, crest, foot, ...) and
    // its crest line (line strip); x, y in pixels of the 3D area (y down)
    struct Mesh
    {
        std::vector<float>   curtXY;    // 2 per vertex
        std::vector<uint8_t> curtRGBA;  // 4 per vertex
        std::vector<float>   lineXY;
        std::vector<uint8_t> lineRGBA;
        struct Row { int curtFirst, curtCount, lineFirst, lineCount; };
        std::vector<Row> rows;          // back to front (the drawing order)
    };

    Pan3DStack();

    void clear();
    // One waterfall line: dataN values for [F0, F1], then stripN values of synthetic noise
    // that fill everything outside; noiseDb = the noise floor of the visible part (or NaN)
    void addRow(const float *db, int dataN, int stripN, double F0, double F1, float noiseDb);
    bool empty() const { return count == 0; }
    float floorDb() const { return floorValid ? floorAnchor : -150.0f; }

    void build(const Params &p, Mesh &m) const;

private:
    struct Row
    {
        std::vector<float> db;      // the cleaned row, dataN values
        std::vector<float> strip;   // its noise strip
        double F0 = 0, F1 = 0;
        unsigned long long id = 0;  // a new row: a new id (the cache below)
    };
    std::vector<Row> rows;          // ring, head = the newest
    int head = 0, count = 0;

    // the cleaning (median of 3 raw rows, then the IIR against the previous stored row)
    std::vector<float> raw1, raw2;
    int    rawCount = 0;
    double rawF0 = 0, rawF1 = 0;

    unsigned long long nextId = 0;

    // the rows on the mesh columns, kept while the view and the levels stay
    enum { CL = 512, HL = 1024 };
    struct RowCache
    {
        unsigned long long id = 0;
        std::vector<float> h;               // crest height 0..1 (strength^Z_CURVE)
        std::vector<unsigned short> top, foot;  // colour indices
        std::vector<float> flat;            // crest line factor
    };
    mutable std::vector<RowCache> cache;
    mutable bool   cacheValid = false;
    mutable int    cM = 0, cGain = 0, cLut = 0, cLutN = 0;
    mutable double cF0 = 0, cFs = 0;
    mutable float  cFloor = 0, cRange = 0;
    mutable unsigned char colTab[CL][3];

    bool  floorValid = false;
    float floorAnchor = -150.0f;

    void sampleRow(const Row &r, double fa, double fb, int n, float *out) const;
};

#endif // PAN3DSTACK_H
