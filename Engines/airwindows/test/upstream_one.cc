// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// One UNMODIFIED upstream effect per object file: c++ -DEFF=Air4 -Iupstream/Air4 ... (each upstream source defines the
// same global names, so they cannot share a file). `private` is opened only to seed its noise generator like the port's.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <set>
#include <string>
#define private public
#define CAT2(a, b) a##b
#define CAT(a, b) CAT2 (a, b)
#define STR2(x) #x
#define STR(x) STR2(x)
#define createEffectInstance CAT (createUpstream, EFF)
#include STR(EFF.cpp)
#include STR(CAT (EFF, Proc.cpp))
void CAT (seedUpstream, EFF) (AudioEffect* e, uint32_t l, uint32_t r) { auto* x = static_cast<EFF*> (e); x->fpdL = l; x->fpdR = r; }
