/* SPDX-License-Identifier: MIT
 * Copyright (C) 2026 the EMBER16 authors
 * Just enough of a plug-in base class to compile the UNMODIFIED Airwindows sources in ../../upstream for the tests.
 * Written from what those sources call; no Steinberg SDK code. Tests only: never part of airwindows.e16fx. */
#ifndef __audioeffect__
#define __audioeffect__
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
typedef int32_t VstInt32;
typedef intptr_t (*audioMasterCallback)(void);
enum VstPlugCategory { kPlugCategEffect = 1 };
enum { kVstMaxProgNameLen = 24, kVstMaxParamStrLen = 8, kVstMaxVendorStrLen = 64, kVstMaxProductStrLen = 64 };
inline char* vst_strncpy (char* d, const char* s, size_t n) { std::strncpy (d, s, n); d[n - 1] = 0; return d; }
class AudioEffect
{
public:
    virtual ~AudioEffect() {}
    virtual void processReplacing (float**, float**, VstInt32) = 0;
    virtual void processDoubleReplacing (double**, double**, VstInt32) = 0;
    virtual void setParameter (VstInt32, float) = 0;
    virtual float getParameter (VstInt32) = 0;
    float rate = 44100.0f;
    float getSampleRate() const { return rate; }
};
class AudioEffectX : public AudioEffect
{
public:
    AudioEffectX (audioMasterCallback, VstInt32, VstInt32) {}
    void setNumInputs (int) {} void setNumOutputs (int) {} void setUniqueID (unsigned long) {}
    void canProcessReplacing() {} void canDoubleReplacing() {} void programsAreChunks (bool) {}
    void float2string (float v, char* t, VstInt32 n) { std::snprintf (t, (size_t) n, "%f", (double) v); }
    void int2string (VstInt32 v, char* t, VstInt32 n) { std::snprintf (t, (size_t) n, "%d", v); }
    void dB2string (float v, char* t, VstInt32 n) { std::snprintf (t, (size_t) n, "%f", 20.0 * std::log10 ((double) v)); }
};
#endif
