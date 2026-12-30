# Changes to the upstream code

Upstream: pichenettes/eurorack f4cfa7697095a28d292bff758beb51deb49b5a86 (elements/dsp, elements/resources.*,
elements/drivers/debug_pin.h) and its stmlib (stmlib/dsp, stmlib/utils, stmlib.h). Built with -DTEST.

1. `stmlib/utils/random.h`: the generator state is read through a thread-local pointer to the RENDERING VOICE's own word
   (as in Engines/plaits/upstream, same file): voices render on several cores at once. Null = the original global.

The engine itself compiles exciter.cc, tube.cc, multistage_envelope.cc, resources.cc, random.cc and units.cc; part.cc, voice.cc,
resonator.cc, string.cc and ominous_voice.cc are here for the comparison test only (test/null_test.cc).
