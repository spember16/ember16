// A9 ESTIMATES (Engines/dreams/COST.md): us per 64-frame 44.1 kHz block per voice; from the Mac bench
// (tools/instruments_test.sh dreams-bench, min of 3 runs avg / median worst) x 33 avg, max (1.5 x avg, Mac worst x 15) worst.
// BIOME (0): the parts keep their Biome's models; cross-checked against Mutable Dreams' own A9 measurement of its
// heaviest factory Biome (worst block 433 us - 127 us FX floor = ~306 us for six parts = ~51 us a voice): 38 / 69.
const e16_cost kModelCost[25] = {
    { 38, 69 }   /*  0 BIOME */,
    { 63, 102 }   /*  1 PLAITS KICK */,
    { 53, 91 }   /*  2 PLAITS SNARE */,
    { 44, 66 }   /*  3 PLAITS HAT */,
    { 86, 129 }   /*  4 PLAITS FM */,
    { 32, 74 }   /*  5 PLAITS VA */,
    { 36, 54 }   /*  6 RINGS MODAL */,
    { 39, 80 }   /*  7 PLAITS HARMONIC */,
    { 37, 56 }   /*  8 CHOIR */,
    { 29, 79 }   /*  9 BASS */,
    { 44, 66 }   /* 10 ELEMENTS */,
    { 35, 52 }   /* 11 MELLOW */,
    { 31, 46 }   /* 12 SATIN */,
    { 31, 46 }   /* 13 VELVET KEYS */,
    { 32, 80 }   /* 14 SPECTRAL */,
    { 28, 42 }   /* 15 BREATH */,
    { 35, 95 }   /* 16 CEDAR */,
    { 36, 54 }   /* 17 REED */,
    { 26, 39 }   /* 18 SKIN */,
    { 35, 91 }   /* 19 BOWED */,
    { 30, 45 }   /* 20 AERO */,
    { 29, 83 }   /* 21 FELT */,
    { 31, 46 }   /* 22 SILK */,
    { 33, 94 }   /* 23 COPPER */,
    { 31, 46 }   /* 24 VOWEL */
};
// INTERNAL FX (grains, echo, room, shimmer, finish) once per instrument: Mac ~1.1 us a block x ~93 (the CLAP port's own
// A9 / Mac ratio of its FX floor: 127 / 1.37 us), worst x 1.5
// + the FINISH stage all on (AIR 3, WIDTH, CHORUS, VINTAGE, SHIMMER 2; ONBOARD runs AIR / WIDTH / CHORUS too): Mac +0.7 us
// (ONBOARD) / +0.9 us (INTERNAL) a block x ~60 (between the voices' 33 and the FX floor's 93) = ~+50 / +80 worst
// [instsched] MEASURED on the unit (2.0 734f35a, kernel 6.12, ALL CORES, 11 FX tracks; run20s.log): the CLAP port with
// its voices silent and only the FX tail ringing (out peak -50..-70 dB) costs avg 189-197 / max 322-404 us a block (the
// estimate above said 160 / 250; the A9's FX floor runs ~2x the CLAP README's 127 us with the FINISH stages on and the
// other cores busy). With voices: the CLAP avg 279-303 / max 436-593, DREAMS INTERNAL avg 306-334 / max 568-922 (about
// 3-4 Biome voices: (330 - 200) / 38 = 3.4, the BIOME row stands). Declared: the measured FX-only figures, rounded up.
// The host also measures both on the unit and uses its own figure where it is higher (E16Instrument::voiceLimit).
const e16_cost kSharedCost = { 200, 400 };
// [stop-grain] FX ONBOARD + GRAINS: the grains, the output stage and FINISH, no room / echo / shimmer. Mac (dreams-bench,
// Biome 42): ONBOARD 9.26, + GRAINS 10.03 (+0.76), INTERNAL 10.39 (+1.13) us a block: the grains are ~2/3 of INTERNAL's
// FX part (about 0.7 of a Biome voice, 1.06 us on the Mac). A9: 2/3 of the measured INTERNAL figures. The engine declares
// one static shared_cost (INTERNAL's, the dearest), so an ONBOARD + GRAINS instrument gets the conservative limit; this is
// the figure for a future per-mode cost (and COST.md).
const e16_cost kSharedCostGrains = { 135, 270 };
