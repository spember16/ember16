# Cost of ELEMENTS: ESTIMATES, not measured on the unit

One voice, 32 kHz, against the original at the same rate (percent of a Mac core, best of 3, tools/elements_test.sh):

| MODEL | the original | here | | the original on the SP-16 (bench 2026-12-23) |
|---|---|---|---|---|
| MODAL, struck | 0.226 | 0.058 .. 0.062 | 3.7 .. 3.9 x | 12.9 % of a core |
| MODAL, bow + blow + strike | 0.168 | 0.110 | 1.5 x | |
| STRING | 0.105 | 0.049 | 2.2 x | 5.4 % |
| STRINGS (five) | 0.308 | 0.129 | 2.4 x | 10.5 % |

A9 estimate a voice and 64-frame block (1451 us), from two sides: Mac x 33 (the ratio of the other engines) .. the original's measured
A9 cost divided by the gain on the Mac:

| | estimate | of one core | declared (elements_cost.inc), average / worst |
|---|---|---|---|
| MODAL, struck, all 52 modes ringing | 28 .. 50 us | 2 .. 3.5 % | 55 / 100 us |
| MODAL, bowed or blown | 53 .. 95 us | 3.6 .. 6.5 % | |
| STRING | 23 .. 36 us | 1.6 .. 2.5 % | 40 / 75 us |
| STRINGS | 62 .. 90 us | 4.3 .. 6.2 % | 90 / 135 us |
| the room (SPACE over 55) | 13 .. 22 us, once | 1 .. 1.5 % | 25 / 45 us |

The gain on the unit may be smaller than on the Mac: the A9 does four-at-a-time sums in two steps. Modes that have died away cost
nothing, so a plucked or struck note gets cheaper while it rings; a held note that is over is not rendered at all.
Voice limit from the 900 us budget: 8 (MODAL), 11 (STRING), 6 (STRINGS). Memory: 144 KB a voice (12 voices: 1.7 MB) + 200 KB, all
allocated when the instrument comes up. The library: 0.5 MB (0.33 MB are the module's mallet recordings).
The picture (Mac, a note every 0.5 s): 7 .. 17 us a frame; repainted at FULL: WOOD 0.46, SKIN 0.92, GLASS 0.68, STRING 1.3, METAL 2.4 million
screen pixels a second (PLAITS' average 0.82, its dearest 3.6).
TODO on the unit: measure, fill elements_cost.inc, drop E16_ENGINE_COST_ESTIMATE.
