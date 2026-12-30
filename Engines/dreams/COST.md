# DREAMS cost

**ESTIMATES** (the engine declares `E16_ENGINE_COST_ESTIMATE`; replace with unit measurements, docs/ENGINES.md section 7).

Mac (Apple M-series): `tools/instruments_test.sh dreams-bench` (= `build/mac/instruments_test build/mac/Engines dreams-bench`):
each model forced on four parts (MODEL), notes retriggered every 0.36 s, FX ONBOARD, the block time divided by the
voices sounding; min of 3 runs (avg), median of 3 (worst block; Mac worst blocks are mostly scheduler noise).
A9 = the method PLAITS used, from Mutable Dreams' own Mac / unit ratios (its CLAP README: 168 / 5.1 us average,
433 / 30 us worst block): avg x 33, worst = max (1.5 x A9 avg, Mac worst x 15). Per voice, per 64-frame 44.1 kHz block.

| # | Model | Mac avg | Mac worst | A9 est. avg | A9 est. worst |
|---|---|---|---|---|---|
| 0 | BIOME | 1.07 | 2.82 | 38 | 69 |
| 1 | PLAITS KICK | 1.92 | 6.82 | 63 | 102 |
| 2 | PLAITS SNARE | 1.62 | 6.04 | 53 | 91 |
| 3 | PLAITS HAT | 1.34 | 1.86 | 44 | 66 |
| 4 | PLAITS FM | 2.62 | 7.51 | 86 | 129 |
| 5 | PLAITS VA | 0.96 | 4.94 | 32 | 74 |
| 6 | RINGS MODAL | 1.08 | 1.29 | 36 | 54 |
| 7 | PLAITS HARMONIC | 1.17 | 5.36 | 39 | 80 |
| 8 | CHOIR | 1.12 | 1.67 | 37 | 56 |
| 9 | BASS | 0.88 | 5.29 | 29 | 79 |
| 10 | ELEMENTS | 1.32 | 2.32 | 44 | 66 |
| 11 | MELLOW | 1.06 | 1.79 | 35 | 52 |
| 12 | SATIN | 0.95 | 1.21 | 31 | 46 |
| 13 | VELVET KEYS | 0.93 | 1.83 | 31 | 46 |
| 14 | SPECTRAL | 0.96 | 5.32 | 32 | 80 |
| 15 | BREATH | 0.86 | 1.11 | 28 | 42 |
| 16 | CEDAR | 1.06 | 6.32 | 35 | 95 |
| 17 | REED | 1.08 | 1.38 | 36 | 54 |
| 18 | SKIN | 0.80 | 1.19 | 26 | 39 |
| 19 | BOWED | 1.06 | 6.08 | 35 | 91 |
| 20 | AERO | 0.90 | 1.11 | 30 | 45 |
| 21 | FELT | 0.89 | 5.56 | 29 | 83 |
| 22 | SILK | 0.94 | 1.76 | 31 | 46 |
| 23 | COPPER | 1.01 | 6.24 | 33 | 94 |
| 24 | VOWEL | 0.94 | 1.14 | 31 | 46 |

BIOME (0, the default: each part keeps its Biome's model) is declared as the mean of the 24 models, 38 / 69 us, and
that agrees with the one real A9 number there is for whole Biomes: Mutable Dreams' bench on the unit, worst block 433 us
with its 127 us FX floor = ~306 us for six parts, ~51 us a voice (its worst factory Biome, Dust Ritual 270 us
average). **Risk:** a project whose parts are all heavy models (FM, KICK, CEDAR via TONE n, or a user Biome) can go
over the declared BIOME worst; the host's voice limit then is not a guarantee. The unit table (checklist 13) settles
it; until then a cautious user sets MODEL or VOICES.

**Shared (INTERNAL FX: grains, echo, room, shimmer, finish), once per instrument while it rings:** Mac ~1.1 us a block
(INTERNAL minus ONBOARD with one voice) x ~93 (the CLAP port's FX floor on the A9: 127 us stopped-and-ringing against
1.37 us on the Mac, before its NEON room / grains) -> declared {110, 170} us. ONBOARD (the default) costs ~0 here: the
track's own inserts / sends do the room and echo. The declared shared cost is the INTERNAL one in both modes (the
interface has one static shared_cost), so the voice limit is the conservative one.

**FINISH** (dreams-screen): AIR / WIDTH / CHORUS run on the summed output in both FX modes, VINTAGE in each voice
(a few operations a block), SHIMMER 2 / ROOM HOLD inside the room. All on: Mac +0.7 us a block (ONBOARD), +0.9 us
(INTERNAL); A9 estimate x ~60 = ~+50 us avg / +80 us worst. Declared shared cost now {160, 250} (INTERNAL + FINISH).
Off costs nothing (the stages are skipped when off and settled).

**Measured on the unit** (instrument-sched, from the 2.0 log of 2026-12-22: kernel 6.12, ALL CORES, 11 FX tracks):
the .clap with its voices silent and only the FX tail ringing costs avg 189-197 / max 322-404 us a block, with voices
avg 279-303 / max 436-593; DREAMS INTERNAL avg 306-334 / max 568-922 (3-4 Biome voices). The shared cost is now declared
from that: {200, 400}. The host also times the dearest voice and the shared part (1 piece in 16) and uses its own
figure where it is higher (E16Instrument::voiceLimit; the per-10 s "instrument" log line shows both).

**Voice limit** (default budget 900 us an instrument): (900 - 400) / model worst: FM 3 voices, KICK 4, BIOME 7, the
light original voices 10-12 (VOICES caps). Near the block's deadline (80 % of the period used) the host fades out the
quietest generated (else released) voice over one piece instead of running over (design 9.3). Dreams plays one note per part, six parts: the BIOME default leaves room for
tails.

**For comparison, Mutable Dreams itself on the unit** (its CLAP README, before its NEON work): 168 us average for all
six tracks + FX, 433 us worst block, 127 us stopped with the room ringing; the .clap in EMBER16 195 us average,
501-535 us worst. In DREAMS the voices run on cores 1-3 (multicore voice pass) and ONBOARD drops the 100+ us FX floor.

**FX ONBOARD + GRAINS** (stop-grain): Dreams' grain stage with ONBOARD (no room / echo / shimmer). Mac, Biome 42, the
whole instrument a block (best of 3): ONBOARD 9.26 us, ONBOARD + GRAINS 10.03 (+0.76), INTERNAL 10.39 (+1.13 over
ONBOARD): the grains are about two thirds of INTERNAL's FX part, about 0.7 of a Biome voice (1.06 us on the Mac). A9
estimate: two thirds of the measured INTERNAL shared cost = {135, 270} (`kSharedCostGrains`, not declared to the host:
`shared_cost` is one static field, INTERNAL's, so the limit stays conservative). GRAINS OFF (the default) runs and
allocates nothing more than before (the tape is in the engine state anyway).
