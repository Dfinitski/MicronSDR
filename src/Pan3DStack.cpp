/*
 * This file is part of MicronSDR, a modified version of ExpertSDR
 *
 * MicronSDR is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 *
 * 3D panorama, "stacked spectra" style (after AetherSDR 3DSS) - see Pan3DStack.h
 */

#include "Pan3DStack.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr float TEMPORAL_NEW = 0.60f;   // the IIR in time: the share of the new row
constexpr int   RING = Pan3DStack::ROWS + 2;    // + the row leaving at the back

inline float median3(float a, float b, float c)
{
    return std::max(std::min(a, b), std::min(std::max(a, b), c));
}

inline float clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

inline float smoothstep(float e0, float e1, float x)
{
    float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

bool sameFrame(double a0, double a1, double b0, double b1)
{
    const double tol = std::max(1.0, std::fabs(a1)) * 1e-9;
    return std::fabs(a0 - b0) <= tol && std::fabs(a1 - b1) <= tol;
}

// the noise floor of a row when the panorama has none: the 20 % point of its values
float rowFloor(const float *db, int n)
{
    std::vector<float> v(db, db + n);
    const size_t k = v.size() / 5;
    std::nth_element(v.begin(), v.begin() + k, v.end());
    return v[k];
}

} // namespace

Pan3DStack::Pan3DStack()
{
    rows.resize(RING);
    cache.resize(RING);
}

void Pan3DStack::clear()
{
    head = 0;
    count = 0;
    rawCount = 0;
    floorValid = false;
    cacheValid = false;
}

void Pan3DStack::addRow(const float *db, int dataN, int stripN, double F0, double F1, float noiseDb)
{
    if(!db || dataN <= 1 || !(F1 > F0))
        return;
    dataN = std::min(dataN, (int)MAX_BINS);
    stripN = std::max(0, std::min(stripN, (int)MAX_BINS));

    // the cleaning: only while the bins keep their frequencies (the same range)
    const bool same = rawCount > 0 && (int)raw1.size() == dataN && sameFrame(rawF0, rawF1, F0, F1);
    if(!same)
        rawCount = 0;
    std::vector<float> med(db, db + dataN);
    if(rawCount >= 2)
        for(int i = 0; i < dataN; i++)
            med[i] = median3(db[i], raw1[i], raw2[i]);
    raw2.swap(raw1);
    raw1.assign(db, db + dataN);
    rawCount = std::min(rawCount + 1, 2);
    rawF0 = F0;
    rawF1 = F1;

    const Row *prev = (same && count > 0) ? &rows[head] : nullptr;
    head = (head - 1 + RING) % RING;
    Row &r = rows[head];
    r.db.resize(dataN);
    for(int i = 0; i < dataN; i++)
    {
        const float a = med[std::max(0, i - 1)], b = med[i], c = med[std::min(dataN - 1, i + 1)];
        float v = 0.25f*a + 0.5f*b + 0.25f*c;
        if(prev && (int)prev->db.size() == dataN)
            v = TEMPORAL_NEW*v + (1.0f - TEMPORAL_NEW)*prev->db[i];
        r.db[i] = v;
    }
    // the noise strip (outside the received range): smoothed along the frequency too
    r.strip.resize(stripN);
    for(int i = 0; i < stripN; i++)
    {
        const float *q = db + dataN;
        r.strip[i] = 0.25f*q[std::max(0, i - 1)] + 0.5f*q[i] + 0.25f*q[std::min(stripN - 1, i + 1)];
    }
    r.F0 = F0;
    r.F1 = F1;
    r.id = ++nextId;
    count = std::min(count + 1, (int)RING);

    // the floor: follows the noise slowly, at once after a jump
    float nf = std::isfinite(noiseDb) && noiseDb > -500.0f ? noiseDb : rowFloor(r.db.data(), dataN);
    if(!floorValid || std::fabs(nf - floorAnchor) > 18.0f)
    {
        floorAnchor = nf;
        floorValid = true;
    }
    else
        floorAnchor += 0.04f * (nf - floorAnchor);
}

// The row on n columns from frequency fa, step fs apart: a column wider than a bin takes the
// maximum of its bins (no carrier lost), a narrower one the linear interpolation at its
// centre. Outside the received range: the noise strip of the row, repeated (as the waterfall).
void Pan3DStack::sampleRow(const Row &r, double fa, double fs, int n, float *out) const
{
    const int dataN = (int)r.db.size();
    const int stripN = (int)r.strip.size();
    const float *db = r.db.data();
    auto fetch = [&](long j) -> float {
        if(j >= 0 && j < dataN)
            return db[j];
        if(stripN <= 0)
            return db[j < 0 ? 0 : dataN - 1];
        long k = j % stripN;
        if(k < 0)
            k += stripN;
        return r.strip[k];
    };
    const double binHz = (r.F1 - r.F0) / dataN;
    const double span = fs / binHz;             // bins per column
    for(int x = 0; x < n; x++)
    {
        const double fc = fa + x*fs;
        const double jc = (fc - r.F0) / binHz - 0.5;    // bin centres at j + 0.5
        if(span <= 1.0)
        {
            const long j = (long)std::floor(jc);
            const float f = (float)(jc - j);
            const float a = fetch(j), b = fetch(j + 1);
            out[x] = a + f*(b - a);
        }
        else
        {
            long j0 = (long)std::floor(jc - span*0.5 + 0.5);
            long j1 = (long)std::floor(jc + span*0.5 + 0.5);
            if(j1 <= j0)
                j1 = j0 + 1;
            float m = fetch(j0);
            for(long j = j0 + 1; j < j1; j++)
                m = std::max(m, fetch(j));
            out[x] = m;
        }
    }
}

void Pan3DStack::build(const Params &p, Mesh &m) const
{
    m.curtXY.clear();
    m.curtRGBA.clear();
    m.lineXY.clear();
    m.lineRGBA.clear();
    m.rows.clear();
    if(count == 0 || p.w < 8 || p.h < 8 || !(p.f1 > p.f0) || !p.lut || p.lutN < 2)
        return;

    const float W = (float)p.w, H = (float)p.h;
    const float floorDb = std::round((floorAnchor + p.floorOffsetDb) * 2.0f) / 2.0f;   // 0.5 dB steps
    const float range = std::max(p.rangeDb, 10.0f);
    const float colorRange = std::min(range, COLOR_SPAN);
    const int gain = std::min(std::max(p.gain, 0), 100);
    // "3D span": the frequency range of a row, 1 .. 1/BACK_WIDTH screens
    const float spanF = 1.0f + std::min(std::max(p.spanPct, 0), 100) / 100.0f * (1.0f/BACK_WIDTH - 1.0f);
    // one mesh column per screen pixel of the front row
    const int M = std::min(2048, std::max(64, (int)std::ceil(W * spanF)));
    const double viewHz = p.f1 - p.f0;
    const double rowHz = viewHz * spanF;
    const double fStart = p.f0 + viewHz*0.5 - rowHz*0.5;
    const double fStep = rowHz / (M - 1);
    const double phase = std::min(std::max(p.phase, 0.0), 1.0);

    // the rows on the mesh columns (heights and colours) are kept while the view, the levels
    // and the palette stay: then a frame only moves them
    const bool keyChanged = !cacheValid || M != cM || fStart != cF0 || fStep != cFs || floorDb != cFloor ||
                            range != cRange || gain != cGain || p.lutToken != cLut || p.lutN != cLutN;
    if(keyChanged)
    {
        cacheValid = true;
        cM = M;
        cF0 = fStart;
        cFs = fStep;
        cFloor = floorDb;
        cRange = range;
        cGain = gain;
        cLut = p.lutToken;
        cLutN = p.lutN;
        // colour table with the gamma of "3D gain": strength 0..1 -> palette
        const float gamma = std::pow(4.0f, (50.0f - gain) / 50.0f);
        for(int i = 0; i < CL; i++)
        {
            float sg = std::pow((float)i / (CL - 1), gamma);
            int k = (int)(sg * (p.lutN - 1) + 0.5f);
            k = std::min(std::max(k, 0), p.lutN - 1);
            colTab[i][0] = p.lut[k][0];
            colTab[i][1] = p.lut[k][1];
            colTab[i][2] = p.lut[k][2];
        }
        for(auto &c : cache)
            c.id = 0;
    }
    // height = strength^Z_CURVE, from a table
    static float hPow[HL + 1];
    static bool hPowDone = false;
    if(!hPowDone)
    {
        for(int i = 0; i <= HL; i++)
            hPow[i] = std::pow((float)i / HL, Z_CURVE);
        hPowDone = true;
    }

    const float bgR = p.bg[0]*255.0f, bgG = p.bg[1]*255.0f, bgB = p.bg[2]*255.0f;
    std::vector<float> s(M);
    const int nRows = std::min(count, (int)RING);
    m.curtXY.resize((size_t)nRows * M * 4);
    m.curtRGBA.resize((size_t)nRows * M * 8);
    m.lineXY.resize((size_t)nRows * M * 2);
    m.lineRGBA.resize((size_t)nRows * M * 4);
    float *cxy = m.curtXY.data();
    uint8_t *crgba = m.curtRGBA.data();
    float *lxy = m.lineXY.data();
    uint8_t *lrgba = m.lineRGBA.data();
    int nCurt = 0, nLine = 0;              // vertices written
    // the screen units of the mesh columns and the fade of the row ends (depth independent)
    std::vector<float> fu(M), endU(M);
    for(int j = 0; j < M; j++)
    {
        const float u = (float)j / (M - 1);
        fu[j] = 0.5f + (u - 0.5f) * spanF;
        endU[j] = std::min(u, 1.0f - u) * spanF;
    }

    for(int age = nRows - 1; age >= 0; age--)       // back to front
    {
        const float v = (float)((age + phase) / ROWS);   // the depth 0 (front) .. 1 (back)
        if(v > 1.0f)
            continue;
        // the row leaving at the back fades out, the one coming in at the front fades in
        const float rowAlpha = clamp01((1.0f - v) * ROWS) * clamp01((float)(age + phase) * 4.0f);
        if(rowAlpha <= 0.0f)
            continue;
        const int ring = (head + age) % RING;
        const Row &r = rows[ring];
        RowCache &c = cache[ring];
        if(c.id != r.id || (int)c.h.size() != M)
        {
            c.id = r.id;
            c.h.resize(M);
            c.top.resize(M);
            c.foot.resize(M);
            c.flat.resize(M);
            sampleRow(r, fStart, fStep, M, s.data());
            for(int j = 0; j < M; j++)
            {
                const float sl = clamp01((s[j] - floorDb) / range);
                const float cs = clamp01((s[j] - floorDb) / colorRange);
                c.h[j] = hPow[(int)(sl * HL + 0.5f)];
                c.top[j] = (unsigned short)(cs * (CL - 1) + 0.5f);          // crest: its full colour
                c.foot[j] = (unsigned short)(cs * 0.6f * (CL - 1) + 0.5f);  // foot: 60 % of it
                // a weak (flat) crest line is fainter
                c.flat[j] = 1.0f - 0.58f * (1.0f - smoothstep(0.0f, 0.035f, cs));
            }
        }

        const float wd = 1.0f - v * (1.0f - BACK_WIDTH);   // the width of this row
        const float baseY = (1.0f - v * DEPTH_SPAN) * H;
        const float ridgeMax = FRONT_RIDGE * wd * H;
        const float fade = 1.0f - v;
        const float hazeK = v * HAZE;
        const float keep = 1.0f - hazeK;
        const float hR = bgR*hazeK, hG = bgG*hazeK, hB = bgB*hazeK;
        const float xScale = wd * W, xOff = (0.5f - 0.5f*wd) * W;
        const float endPx = wd * W;

        Mesh::Row mr;
        mr.curtFirst = nCurt;
        mr.lineFirst = nLine;
        // the crest line: neutral light, brighter at the front (dss_mesh.frag)
        const float lineMix = 0.45f + 0.55f*fade;
        const unsigned char lr = (unsigned char)(bgR + (0.92f*255.0f - bgR)*lineMix);
        const unsigned char lg = (unsigned char)(bgG + (0.92f*255.0f - bgG)*lineMix);
        const unsigned char lb = (unsigned char)(bgB + (0.92f*255.0f - bgB)*lineMix);
        const float lineA = (0.12f + 0.5f*fade) * rowAlpha * 255.0f;

        for(int j = 0; j < M; j++)
        {
            const float x = xOff + fu[j] * xScale;
            const float top = baseY - c.h[j] * ridgeMax;
            // the ends of a row fade over 8 pixels (the comb of the stacked row ends)
            const float side = smoothstep(0.0f, 8.0f, endU[j] * endPx);
            const unsigned char A = (unsigned char)(rowAlpha * side * 255.0f + 0.5f);
            const unsigned char *ct = colTab[c.top[j]];
            const unsigned char *cf = colTab[c.foot[j]];
            cxy[0] = x;
            cxy[1] = top;
            cxy[2] = x;
            cxy[3] = baseY;
            cxy += 4;
            crgba[0] = (unsigned char)(ct[0]*keep + hR);
            crgba[1] = (unsigned char)(ct[1]*keep + hG);
            crgba[2] = (unsigned char)(ct[2]*keep + hB);
            crgba[3] = A;
            crgba[4] = (unsigned char)(cf[0]*keep + hR);
            crgba[5] = (unsigned char)(cf[1]*keep + hG);
            crgba[6] = (unsigned char)(cf[2]*keep + hB);
            crgba[7] = A;
            crgba += 8;
            lxy[0] = x;
            lxy[1] = top;
            lxy += 2;
            lrgba[0] = lr;
            lrgba[1] = lg;
            lrgba[2] = lb;
            lrgba[3] = (unsigned char)(lineA * c.flat[j] * side + 0.5f);
            lrgba += 4;
        }
        nCurt += 2 * M;
        nLine += M;
        mr.curtCount = 2 * M;
        mr.lineCount = M;
        m.rows.push_back(mr);
    }
    m.curtXY.resize((size_t)nCurt * 2);
    m.curtRGBA.resize((size_t)nCurt * 4);
    m.lineXY.resize((size_t)nLine * 2);
    m.lineRGBA.resize((size_t)nLine * 4);
}
