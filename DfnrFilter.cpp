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
 * DfnrFilter - DFNNR (DeepFilterNet3) of the NR button, see DfnrFilter.h.
 */
#include "DfnrFilter.h"

#include <algorithm>
#include <cmath>
#include <mutex>

#ifndef DFNR_TEST
#include <QByteArray>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QLibrary>
#endif

namespace {
    const double kTargetRms = 0.05;     // the level the model gets, -26 dBFS
    const double kTauUp = 0.2;          // s: the level tracking, rising
    const double kTauDown = 2.0;        // s: falling
    const double kRate = 48000.0;
    // the model's delay: STFT (fft 960 - hop 480) + 2 frames of look-ahead (DeepFilterNet3)
    const int kModelDelayFrames = 3;
}

#ifndef DFNR_TEST
// deepfilter.dll (next to MicronSDR.exe) and DeepFilterNet3_onnx.tar.gz: once
const DfnrFilter::Api *DfnrFilter::api(const char **modelPath, const char **why)
{
    static std::once_flag once;
    static Api api;
    static bool ok = false;
    static QByteArray model, reason;
    std::call_once(once, [] {
        const QString dir = QCoreApplication::applicationDirPath();
        QLibrary *lib = new QLibrary(dir + "/deepfilter");     // never unloaded
        if(!lib->load())
        {
            reason = ("deepfilter.dll: " + lib->errorString() +
                      " (it needs the Microsoft Visual C++ 2015-2022 runtime, VCRUNTIME140.dll)").toUtf8();
            qWarning() << "DFNNR:" << reason.constData();
            return;
        }
        api.create = (decltype(api.create))lib->resolve("df_create");
        api.frameLength = (decltype(api.frameLength))lib->resolve("df_get_frame_length");
        api.setAttenLim = (decltype(api.setAttenLim))lib->resolve("df_set_atten_lim");
        api.setPostFilterBeta = (decltype(api.setPostFilterBeta))lib->resolve("df_set_post_filter_beta");
        api.processFrame = (decltype(api.processFrame))lib->resolve("df_process_frame");
        api.free = (decltype(api.free))lib->resolve("df_free");
        if(!api.create || !api.frameLength || !api.setAttenLim || !api.setPostFilterBeta ||
           !api.processFrame || !api.free)
        {
            reason = "deepfilter.dll: not the libDF C API (df_create ...)";
            qWarning() << "DFNNR:" << reason.constData();
            return;
        }
        const QString m = dir + "/DeepFilterNet3_onnx.tar.gz";
        if(!QFile::exists(m))
        {
            reason = ("the model is missing: " + QDir::toNativeSeparators(m)).toUtf8();
            qWarning() << "DFNNR:" << reason.constData();
            return;
        }
        model = QDir::toNativeSeparators(m).toUtf8();
        ok = true;
        qInfo() << "DFNNR: deepfilter.dll loaded, model" << model.constData();
    });
    if(modelPath)
        *modelPath = ok ? model.constData() : nullptr;
    if(why)
        *why = ok ? "" : reason.constData();
    return ok ? &api : nullptr;
}
#endif

DfnrFilter::DfnrFilter(const Api *api, const char *modelPath)
    : a(api)
{
    if(!a || !modelPath)
        return;
    st = a->create(modelPath, 100.0f, nullptr);
    if(!st)
    {
#ifndef DFNR_TEST
        qWarning() << "DFNNR: df_create failed," << modelPath;
#endif
        return;
    }
    frame = (int)a->frameLength(st);
    if(frame <= 0 || frame > 8192)
    {
        a->free(st);
        st = nullptr;
        return;
    }
    modelDelay = kModelDelayFrames * frame;
    inBuf.assign(frame, 0.0f);
    outBuf.assign(frame, 0.0f);
    outQ.assign(4 * frame + 8192, 0.0);
    gainQ.assign(modelDelay + 2 * frame, 1.0);
    reset();
}

DfnrFilter::~DfnrFilter()
{
    if(st)
        a->free(st);
}

void DfnrFilter::setParams(double attenDb, double beta)
{
    if(!st)
        return;
    a->setAttenLim(st, (float)attenDb);
    a->setPostFilterBeta(st, (float)beta);
}

void DfnrFilter::reset()
{
    inFill = 0;
    // one frame of silence in the queue: every call then has its n samples (see process)
    std::fill(outQ.begin(), outQ.end(), 0.0);
    outR = 0;
    outN = frame;
    std::fill(gainQ.begin(), gainQ.end(), 1.0);
    gainW = 0;
    env = 0.0;
    envSet = false;
}

int DfnrFilter::delaySamples() const
{
    return st ? frame + modelDelay : 0;
}

void DfnrFilter::process(double *io, int n, int stride)
{
    if(!st)
        return;
    const int cap = (int)outQ.size();
    const int gq = (int)gainQ.size();
    const double kUp = 1.0 / (kTauUp * kRate), kDown = 1.0 / (kTauDown * kRate);
    for(int i = 0; i < n; i++)
    {
        const double x = io[i * stride];
        // the level: one pole, faster up than down
        const double p = x * x;
        if(!envSet)
        {
            env = std::max(p, 1e-12);
            envSet = true;
        }
        else
            env += (p > env ? kUp : kDown) * (p - env);
        const double g = std::clamp(kTargetRms / std::sqrt(env + 1e-30), 1e-6, 1e6);
        // the gain of this sample, for its output modelDelay samples later
        gainQ[gainW] = g;
        gainW = (gainW + 1) % gq;
        inBuf[inFill++] = (float)(x * g);
        if(inFill == frame)
        {
            a->processFrame(st, inBuf.data(), outBuf.data());
            inFill = 0;
            // the gain of the samples that come out now: modelDelay samples old
            int gr = gainW - modelDelay - frame;
            for(int k = 0; k < frame; k++)
            {
                const double gk = gainQ[((gr + k) % gq + gq) % gq];
                if(outN < cap)
                {
                    outQ[(outR + outN) % cap] = outBuf[k] / gk;
                    outN++;
                }
            }
        }
    }
    // the output: n samples from the queue (there are always enough, see reset)
    for(int i = 0; i < n; i++)
    {
        double y = 0.0;
        if(outN > 0)
        {
            y = outQ[outR];
            outR = (outR + 1) % cap;
            outN--;
        }
        io[i * stride] = y;
    }
}
