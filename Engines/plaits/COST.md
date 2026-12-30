# PLAITS cost

Measured on the Mac (Apple M-series, `tools/instruments_test.sh bench`, 4 voices sustained (LPG GATE), parameters moving,
the min of 3 runs, the 48 -> 44.1 kHz resampler included once per instrument). **The A9 numbers are ESTIMATES**: Mac x 33
for the average and the larger of 1.5 x avg / Mac worst x 15 for the worst block, the ratios Mutable Dreams showed between
its Mac bench and the unit (168 / 5.1 us average, 433 / 30 us worst block). The engine declares them with
`E16_ENGINE_COST_ESTIMATE`; replace with unit measurements (docs/ENGINES.md, on-unit checklist).

| # | Model | Mac us / voice avg | Mac worst | A9 est. avg | A9 est. worst |
|---|---|---|---|---|---|
| 0 | VA VCF | 2.31 | 4.16 | 76 | 114 |
| 1 | PHASE DIST | 3.12 | 5.82 | 103 | 154 |
| 2 | 6-OP FM 1 | 2.05 | 4.60 | 68 | 102 |
| 3 | 6-OP FM 2 | 1.92 | 3.92 | 63 | 94 |
| 4 | 6-OP FM 3 | 2.28 | 4.73 | 75 | 112 |
| 5 | WAVE TERRAIN | 2.25 | 5.99 | 74 | 111 |
| 6 | STRING MACHINE | 2.99 | 7.53 | 99 | 148 |
| 7 | CHIPTUNE | 1.45 | 4.60 | 48 | 72 |
| 8 | VIRTUAL ANALOG | 2.54 | 7.32 | 84 | 126 |
| 9 | WAVESHAPING | 1.58 | 2.71 | 52 | 78 |
| 10 | 2-OP FM | 8.21 | 14.66 | 271 | 406 |
| 11 | GRANULAR | 2.94 | 7.14 | 97 | 146 |
| 12 | ADDITIVE | 3.02 | 7.28 | 100 | 150 |
| 13 | WAVETABLE | 2.66 | 6.44 | 88 | 132 |
| 14 | CHORDS | 2.95 | 7.57 | 97 | 146 |
| 15 | SPEECH | 0.96 | 9.32 | 32 | 140 |
| 16 | SWARM | 2.47 | 6.72 | 82 | 123 |
| 17 | FILTERED NOISE | 2.00 | 5.74 | 66 | 99 |
| 18 | PARTICLES | 3.03 | 6.88 | 100 | 150 |
| 19 | STRING | 3.11 | 7.56 | 103 | 154 |
| 20 | MODAL | 2.43 | 6.62 | 80 | 120 |
| 21 | BASS DRUM | 3.28 | 7.54 | 108 | 162 |
| 22 | SNARE DRUM | 1.64 | 4.93 | 54 | 81 |
| 23 | HI-HAT | 2.16 | 5.62 | 71 | 106 |

Declared `voice_cost` = {87, 406} (mean of the averages, the worst model's worst). The voice limit follows the SELECTED model's own worst: with the default
per-instrument budget of 900 us, 2-OP FM gets 2 voices, the typical model (worst ~150 us) 6, CHIPTUNE 12 (capped by VOICES / 16).
The 48 -> 44.1 kHz resampler adds one stereo 32-tap filter per instrument (A9 estimate 6-9 us per block), host side.
