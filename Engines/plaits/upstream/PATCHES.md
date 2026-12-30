# Changes to the upstream code

Upstream: pichenettes/eurorack f4cfa76 (plaits/dsp, plaits/resources.*, plaits/user_data.h), pichenettes/stmlib d18def8
(stmlib/dsp, stmlib/utils, stmlib.h). Only the files Plaits' DSP needs are copied. Built with -DTEST (no flash user data).

1. `stmlib/utils/random.h`: the generator state is read through a thread-local pointer to the RENDERING VOICE's own
   word (set by plaits_e16.cc around each voice render; null = the original global, as upstream). Why: EMBER16 renders
   voices on several cores at once; one shared global would race and make the output depend on which core ran which
   voice first. Each voice starts from upstream's seed (0x21), so a single voice matches upstream exactly.
   The pointer is `__thread` with the initial-exec TLS model (no lazy allocation on an audio core's first render).
