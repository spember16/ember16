# Cost of RINGS: ESTIMATES, not measured on the unit

One stereo instance, 64 frames at 44.1 kHz (one audio block = 1451 us). "Mac" = tools/rings_test.sh on Apple silicon.

The resonators alone, against the original at the same rate (percent of a Mac core, best of 3):

| | 1 note: original, here | 2 notes | 4 notes | the original on a Cortex-A9 (bench, 1 / 2 / 4 notes) |
|---|---|---|---|---|
| MODAL | 0.200, 0.137 (1.5 x) | 0.205, 0.123 (1.7 x) | 0.235, 0.109 (2.2 x) | 9.9 / 9.8 / 9.5 % |
| SYMPATHETIC | 0.229, 0.088 (2.6 x) | 0.251, 0.087 (2.9 x) | 0.292, 0.088 (3.3 x) | 10.1 / 10.5 / 11.3 % |
| STRING | 0.119, 0.078 (1.5 x) | 0.219, 0.078 (2.8 x) | 0.426, 0.078 (5.4 x) | 3.1 / 5.5 / 10.2 % |

(The original sounds one voice at a time and lets the others ring; here every note is struck by every hit.)

The whole effect, ns a block on the Mac (average / worst) and the A9 estimate:

| | Mac, 1 note | Mac, 4 notes | A9 estimate, average |
|---|---|---|---|
| MODAL | 2250 / 2290 | 1870 / 1920 | 62 .. 74 us (4.3 .. 5.1 % of one core) |
| SYMPATHETIC | 1540 / 1630 | 1540 / 1630 | 51 us (3.5 %) |
| STRING | 1370 / 1460 | 1360 / 1420 | 45 us (3.1 %) |

A9 estimate = Mac x 33, the ratio of the other engines (Engines/plaits/COST.md). Two checks: the original's own ratio (9.5 % on an
A9, 0.235 % on the Mac) is 40, which gives MODAL about 5 .. 6 %; llvm-mca's Cortex-A9 model counts 50 cycles a sample for eight
modes, 1.3 .. 1.7 % of a core for the bank without everything around it. Declared (rings_cost.inc): 75 us, worst 150 us, because
while MODEL or NOTES changes two sets of resonators run for 0.2 s. At MIX 0, and once the ring has died away, it costs nothing.
Memory: 198 KB a slot (the strings), all allocated when the effect is picked.
The picture: 20 us a frame on the Mac at 20 frames a second (canvas 254 x 76), nothing at rest.
TODO on the unit: measure, put the numbers into rings_cost.inc and drop E16_EFFECT_COST_ESTIMATE.

# CLOUDS: ESTIMATES, not measured on the unit

The whole effect, ns a 64-frame block on the Mac (average / worst); A9 estimate = Mac x 33 (the other engines' ratio) .. x 49 (this
original's own: 18.2 % of an A9 core at full density against 0.373 % of a Mac core):

| | Mac | A9 estimate |
|---|---|---|
| as picked, held or not | 1130 / 1290 | 37 .. 55 us (2.6 .. 3.8 % of one core) |
| PITCH +7 | 1340 / 1630 | 44 .. 66 us (3.0 .. 4.5 %) |
| DENSITY 100 | 1630 / 1920 | 54 .. 80 us (3.7 .. 5.5 %) |
| everything at 100 | 2560 / 2830 | 85 .. 126 us (5.8 .. 8.7 %) |
| PLAY = FROZEN, waiting; MIX 0 | 70 / 84 | 2 .. 4 us |

Against the original at 32 kHz, percent of a Mac core: 2 .. 10 times faster (3.1 x at the A9 measurement's settings, 5 .. 10 x at the
original pitch without its room). Declared (clouds_cost.inc): 60 us, worst 130 us. Memory: 454 KB a slot (the original on a small, cached 128 KB:
the unit's cache is the open question). The picture: 13 us a frame on the Mac, worst 39.
