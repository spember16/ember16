// The comparison's reference: upstream's dsp.h with another rate / block (force-included before every upstream file).
#ifndef RINGS_DSP_DSP_H_
#define RINGS_DSP_DSP_H_
#include <cstddef>
#include <cmath>
#include "stmlib/stmlib.h"
#define BRYAN_CHORDS
namespace rings {
static const float kSampleRate = REF_RATE;
const float a3 = 440.0f / kSampleRate;
const size_t kMaxBlockSize = REF_BLOCK;
}
#endif
