# lib/dsp: the shared DSP library of EMBER16 Instruments

MIT (so an engine that compiles it in keeps its own licence). Header only. docs/INSTRUMENTS_DESIGN.md section 5.

| File | What | Users |
|---|---|---|
| `e16_resample.h` | 48 kHz -> 44.1 kHz stereo polyphase resampler (147/160, 32 taps) | the host, for engines with `native_rate = 48000` (Plaits) |
| `e16_denormal.h` | the denormal / flush-to-zero policy, `e16_set_ftz()`, `E16_ANTI_DENORMAL` | host, engines, tests |
| `svf_bank.h` | **slot for the Dreams port:** the NEON SVF / modal bank from `mutable-dreams-clap/src/md_svf_bank.h` (GPL-3.0 in Dreams: re-licence or keep it inside the Dreams engine folder) | Dreams (next) |

Rules from the A9 work: rank by the worst block, keep each voice's hot state small (L1 is 32 KB), vectorise across
voices / modes in fours, keep housekeeping per block.
