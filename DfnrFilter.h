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
 * DfnrFilter - DFNNR of the NR button: DeepFilterNet3 (Hendrik Schroeter, Apache-2.0 / MIT),
 * the C API of libDF (deepfilter.dll, as AetherSDR ships it, third_party/deepfilter) loaded at
 * run time; the model DeepFilterNet3_onnx.tar.gz next to MicronSDR.exe. After AetherSDR's
 * DeepFilterFilter (GPL v3): mono, 48 kHz (the rate of the model, no resampling), frames of
 * df_get_frame_length() (480 = 10 ms).
 * For QRxChain's post-processing thread: the audio there is before the AGC, its level anything,
 * so it is brought to about -26 dBFS (slow level tracking) before the model and back after it
 * (the gain of the same samples, delayed by the model's delay).
 */
#ifndef DFNRFILTER_H
#define DFNRFILTER_H

#include <cstdint>
#include <vector>

struct DFState;

class DfnrFilter
{
public:
    // the functions of deepfilter.dll
    struct Api {
        DFState *(*create)(const char *path, float attenLim, const char *logLevel);
        uintptr_t (*frameLength)(DFState *st);
        void (*setAttenLim)(DFState *st, float db);
        void (*setPostFilterBeta)(DFState *st, float beta);
        float (*processFrame)(DFState *st, float *in, float *out);
        void (*free)(DFState *st);
    };

    // deepfilter.dll and the model: loaded once (any thread); null and *why when not there
    static const Api *api(const char **modelPath = nullptr, const char **why = nullptr);
    static bool available() { return api() != nullptr; }

    explicit DfnrFilter(const Api *a, const char *modelPath);   // df_create: slow (the model)
    ~DfnrFilter();
    bool isValid() const { return st != nullptr; }

    void setParams(double attenDb, double beta);
    // n samples of the audio at io[0], io[stride], ... (in place), delayed by delaySamples()
    void process(double *io, int n, int stride);
    void reset();                       // the queues and the level (the model keeps its state)
    int delaySamples() const;           // the queue + the model

private:
    const Api *a;
    DFState *st = nullptr;
    int frame = 0;                      // samples per frame
    int modelDelay = 0;                 // the model's own delay, samples (STFT + look-ahead)
    std::vector<float> inBuf, outBuf;   // one frame
    int inFill = 0;
    std::vector<double> outQ;           // processed samples, a ring
    int outR = 0, outN = 0;
    std::vector<double> gainQ;          // the input gain of every sample, a ring (modelDelay + 2 frames)
    int gainW = 0;
    double env = 0.0;                   // the tracked mean square of the input
    bool envSet = false;
};

#endif
