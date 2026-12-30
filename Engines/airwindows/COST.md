# Cost of the AIRWINDOWS effects: ESTIMATES, not measured on the unit

One stereo instance, 64 frames at 44.1 kHz (one audio block = 1451 us). "Mac" = measured here (tools/airwindows_test.sh,
Apple silicon, best of 5 runs, average / worst block, working settings). "A9" = the declared estimate (aw_cost.inc).

| Effect | Mac ns avg / worst | A9 us avg / worst (estimate) | % of one core (avg) | memory |
|---|---|---|---|---|
| AIR | 870 / 1000 | 28 / 40 | 1.9 | 0.2 KB |
| DE-ESSER | 510 / 580 | 24 / 34 | 1.7 | 2.2 KB |
| SOFT HIGHS | 360 / 420 | 20 / 28 | 1.4 | 0.7 KB |
| SUB BASS | 1420 / 1460 | 50 / 70 | 3.4 | 0.5 KB |
| FILTER GATE | 210 / 460 | 13 / 20 | 0.9 | 0.2 KB |
| FREEZE VERB | 580 / 630 | 50 / 75 | 3.4 | 463 KB |
| for scale: REVERB, GLUE, TAPE 2X | 590, 300, 1210 | | | |

How the A9 column was made: the larger of (a) Mac average x 33 (the ratio the instrument engines use, Engines/plaits/COST.md)
and (b) for the loops it could read, llvm-mca's cycle count for the compiled ARM code on its Cortex-A9 model (it counts
both sides of every branch and no cache misses), rounded up; FREEZE VERB +25 % for its 12 delay lines (463 KB: they live
in L2). Worst = 1.4 .. 1.7 x average. At its defaults every effect except FREEZE VERB returns at once (a compare).
TODO on the unit: run the table there, put the numbers into aw_cost.inc and drop E16_EFFECT_COST_ESTIMATE.
