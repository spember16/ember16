// SPDX-License-Identifier: MIT
// [modelsounds] the ready-made sounds of each MODEL (e16_engine.model_sound). The first of a model is its START: what INIT gives and what
// the player hears on picking the MODEL while the knobs are still at a ready-made sound. Every knob not listed = its default.
// Why STARTs: with every knob at 50 FILTERED NOISE is a band at the key's own pitch behind a dark LPG (a kick, user 2026-12-24), SPEECH one low short word.
// H T M = HARMONICS TIMBRE MORPH, D = DECAY, C = LPG COLOUR, G = LPG MODE, fe te me = the ENV amounts, ax = AUX MIX, oc = OCTAVE, lv = LEVEL
struct ModelSound { int8_t model; const char* name; float H, T, M, D, C; int8_t G; float fe, te, me, ax; int8_t oc; float lv; };
const ModelSound kSounds[] = {
    { 0, "START",       .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 0, "ACID BASS",   .85f, .35f, .30f, .40f, .60f, 0, 0, .45f, 0, 0, -1, .8f },
    { 0, "SOFT PAD",    .20f, .40f, .60f, .80f, .70f, 1, 0, 0, 0, .3f, 0, .8f },
    { 0, "SQUELCH",     .70f, .40f, .30f, .35f, .90f, 0, 0, .50f, 0, 0, 0, .8f },
    { 1, "START",       .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 1, "CZ BASS",     .25f, .35f, .50f, .40f, .60f, 0, 0, .50f, 0, 0, -1, .8f },
    { 1, "RESO SWEEP",  .75f, .40f, .30f, .70f, .90f, 0, 0, .50f, 0, 0, 0, .8f },
    { 1, "GLASS KEYS",  .60f, .20f, .50f, .60f, .80f, 0, 0, .25f, 0, .4f, 1, .8f },
    { 5, "START",       .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 5, "SMOOTH",      .10f, .30f, .50f, .60f, .70f, 0, 0, .20f, 0, 0, 0, .8f },
    { 5, "GROWL",       .80f, .60f, .35f, .50f, .80f, 0, 0, .35f, .20f, 0, -1, .8f },
    { 5, "MOVING",      .40f, .40f, .20f, .80f, .90f, 1, 0, 0, 0, .5f, 0, .8f },
    { 6, "START",       .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 6, "STRING PAD",  .35f, .70f, .40f, .80f, .80f, 1, 0, 0, 0, .5f, 0, .8f },
    { 6, "ORGAN STAB",  .60f, .80f, .90f, .25f, .80f, 0, 0, 0, 0, 0, 0, .8f },
    { 7, "START",       .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 7, "GAME LEAD",   .00f, .10f, .20f, .50f, .50f, 0, 0, .30f, 0, 0, 1, .8f },
    { 7, "CHIP CHORD",  .30f, .30f, .60f, .50f, .50f, 0, 0, .50f, 0, 0, 0, .8f },
    { 8, "START",       .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 8, "FAT SAWS",    .30f, .50f, .85f, .60f, .85f, 0, 0, 0, 0, .3f, 0, .8f },
    { 8, "SUB BASS",    .00f, .50f, .15f, .50f, .25f, 0, 0, 0, 0, 0, -1, .9f },
    { 8, "FIFTHS",      .85f, .50f, .70f, .60f, .80f, 0, 0, 0, 0, 0, 0, .8f },
    { 9, "START",       .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 9, "FOLDED",      .50f, .30f, .50f, .60f, .80f, 0, 0, .60f, 0, 0, 0, .8f },
    { 9, "WEST PLUCK",  .20f, .45f, .60f, .35f, .60f, 0, 0, .35f, 0, 0, 0, .8f },
    { 9, "BUZZ BASS",   .75f, .60f, .70f, .45f, .70f, 0, 0, .20f, 0, 0, -1, .8f },
    { 10, "START",      .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 10, "FM BELL",    .80f, .30f, .50f, .85f, .90f, 0, 0, .35f, 0, 0, 1, .8f },
    { 10, "FM BASS",    .25f, .35f, .55f, .40f, .60f, 0, 0, .40f, 0, 0, -1, .8f },
    { 10, "E PIANO",    .50f, .15f, .50f, .70f, .70f, 0, 0, .25f, 0, 0, 0, .8f },
    { 11, "START",      .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 11, "VOWEL",      .45f, .45f, .30f, .70f, .90f, 1, 0, 0, 0, 0, 0, .8f },
    { 11, "THROAT",     .30f, .30f, .70f, .50f, .80f, 0, 0, .40f, 0, 0, -1, .8f },
    { 12, "START",      .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 12, "PIPE ORGAN", .30f, .20f, .60f, .70f, .90f, 1, 0, 0, 0, .3f, 0, .8f },
    { 12, "HOLLOW",     .70f, .30f, .30f, .60f, .80f, 0, 0, .25f, 0, 0, 0, .8f },
    { 13, "START",      .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 13, "DIGITAL",    .75f, .70f, .20f, .50f, .90f, 0, 0, 0, .40f, 0, 0, .8f },
    { 13, "WAVE SWEEP", .30f, .20f, .20f, .85f, .90f, 0, 0, .60f, .30f, 0, 0, .8f },
    { 14, "START",      .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 14, "HOUSE STAB", .45f, .40f, .30f, .30f, .80f, 0, 0, 0, 0, 0, 0, .8f },
    { 14, "WARM CHORD", .55f, .50f, .10f, .85f, .50f, 0, 0, 0, 0, .3f, 0, .8f },
    { 14, "WAVE CHORD", .70f, .60f, .85f, .60f, .80f, 0, 0, 0, 0, 0, 0, .8f },
    { 15, "START",      .90f, .50f, .00f, .50f, 1.0f, 0, 0, 0, 0, 0, 0, .8f },
    { 15, "ROBOT WORD", .60f, .50f, .50f, .50f, 1.0f, 0, 0, 0, 0, 0, 0, .8f },
    { 15, "SMALL VOICE",.90f, .85f, .30f, .50f, 1.0f, 0, 0, 0, 0, 0, 1, .8f },
    { 15, "BIG VOICE",  .90f, .20f, .60f, .50f, 1.0f, 0, 0, 0, 0, 0, -1, .8f },
    { 15, "AAH",        .10f, .50f, .30f, .80f, 1.0f, 1, 0, 0, .15f, 0, 0, .8f },
    { 16, "START",      .25f, .60f, .75f, .60f, .90f, 0, 0, 0, 0, 0, 0, .8f },
    { 16, "SUPER SAW",  .12f, .90f, .95f, .70f, 1.0f, 1, 0, 0, 0, 0, 0, .8f },
    { 16, "BEES",       .50f, .60f, .60f, .80f, 1.0f, 1, 0, 0, 0, 0, 1, .8f },
    { 16, "SCATTER",    .80f, .40f, .10f, .80f, 1.0f, 0, 0, 0, 0, 0, 1, .8f },
    { 17, "START",      .95f, 1.0f, .00f, .50f, 1.0f, 0, 0, 0, 0, 0, 0, .8f },
    { 17, "NOISE HOLD", .95f, 1.0f, .00f, .50f, 1.0f, 1, 0, 0, 0, 0, 0, .8f },
    { 17, "SHAKER",     1.0f, 1.0f, .10f, .15f, 1.0f, 0, 0, 0, 0, 0, 4, .8f },
    { 17, "WIND",       .50f, 1.0f, .35f, .90f, 1.0f, 1, 0, 0, 0, 0, 2, .8f },
    { 17, "WHISTLE",    .50f, 1.0f, .75f, .70f, 1.0f, 0, 0, 0, 0, 0, 2, .8f },
    { 17, "BIT NOISE",  .90f, .60f, .00f, .50f, 1.0f, 0, 0, 0, 0, 0, 0, .8f },
    { 18, "START",      .60f, .75f, .60f, .70f, 1.0f, 0, 0, 0, 0, 0, 2, .8f },
    { 18, "RAIN",       1.0f, .90f, .55f, .80f, 1.0f, 1, 0, 0, 0, 0, 3, .8f },
    { 18, "DROPS",      .70f, .55f, .90f, .80f, 1.0f, 1, 0, 0, 0, 0, 2, .8f },
    { 18, "CLOUD",      .50f, .85f, .10f, .90f, 1.0f, 1, 0, 0, 0, 0, 1, .8f },
    { 19, "START",      .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 19, "NYLON",      .30f, .30f, .55f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 19, "STEEL",      .35f, .80f, .75f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 19, "MUTED",      .30f, .50f, .15f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 20, "START",      .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 20, "BELL",       .75f, .70f, .85f, .50f, .50f, 0, 0, 0, 0, 0, 1, .8f },
    { 20, "KALIMBA",    .30f, .40f, .45f, .50f, .50f, 0, 0, 0, 0, 0, 1, .8f },
    { 20, "METAL HIT",  .95f, .85f, .40f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 21, "START",      .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 21, "LONG KICK",  .30f, .35f, .85f, .50f, .50f, 0, 0, 0, 0, 0, -1, .8f },
    { 21, "HARD KICK",  .85f, .70f, .50f, .50f, .50f, 0, 0, 0, 0, 1.f, 0, .8f },
    { 21, "TIGHT KICK", .50f, .50f, .20f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 22, "START",      .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 22, "CRISP",      .75f, .60f, .35f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 22, "ROUND",      .25f, .30f, .55f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 22, "OTHER SNARE",.60f, .50f, .45f, .50f, .50f, 0, 0, 0, 0, 1.f, 0, .8f },
    { 23, "START",      .50f, .50f, .50f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 23, "CLOSED",     .55f, .70f, .15f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 23, "OPEN",       .55f, .65f, .80f, .50f, .50f, 0, 0, 0, 0, 0, 0, .8f },
    { 23, "RING HAT",   .20f, .60f, .60f, .50f, .50f, 0, 0, 0, 0, 1.f, 0, .8f },
    { 24, "START",      1.0f, .50f, .00f, .50f, 1.0f, 0, 0, 0, 0, 0, 0, .8f },
    { 24, "WHITE HOLD", 1.0f, .50f, .00f, .50f, 1.0f, 1, 0, 0, 0, 0, 0, .8f },
    { 24, "PINK HOLD",  .50f, .50f, .00f, .50f, 1.0f, 1, 0, 0, 0, 0, 0, .8f },
    { 24, "BROWN HOLD", .00f, .50f, .00f, .50f, 1.0f, 1, 0, 0, 0, 0, 0, .8f },
    { 24, "SHORT HIT",  1.0f, .50f, .00f, .15f, 1.0f, 0, 0, 0, 0, 0, 0, .8f },
    { 24, "THIN TICK",  1.0f, .92f, .00f, .02f, 1.0f, 0, 0, 0, 0, 0, 0, 1.f },
    { 24, "LONG FALL",  1.0f, .50f, .00f, .85f, .40f, 0, 0, 0, 0, 0, 0, .8f },
    { 24, "DARK WASH", .60f, .30f, .00f, .75f, .60f, 0, 0, .40f, 0, 0, 0, .8f },
    { 24, "GRIT",       1.0f, .50f, .45f, .45f, 1.0f, 0, 0, 0, 0, 0, 0, .7f },
    { 24, "VINYL AIR",  .55f, .35f, .00f, .50f, 1.0f, 1, 0, 0, 0, 0, 0, .3f },
};
// the 6-OP FM models hold 32 sounds each, chosen by HARMONICS: here by name (their own names in the ROM, without other makers' trademarks)
const char* const kFmNames[3][32] = {
    { "SOLID BASS", "LOW SYNTH", "TAPE LEAD", "ACID LINE", "FM BASS 3", "ROUND BASS", "FM BASS 1", "ELECTRIC BASS", "SLAP BASS", "RESONANCES", "SYNTH BASS", "POLY SYNTH", "CROMA", "ANALOG 4", "ANALOG A", "ANALOG 6", "BIG ANALOG", "INSERT", "SPIRAL", "TROTT", "GAS HOUSE", "RING DING", "PAPAGAYO", "WINE GLASS", "AMYTAL", "SAMPLED AIR", "WAVES 1", "WAVES 2", "SAMPLED AIR 2", "VOCODER", "SEQUENCE", "BOUNCE" },
    { "E PIANO 1", "E PIANO 2", "WINTER KEYS", "E PIANO C", "STAGE PIANO", "CLAV E PIANO", "SYNTH CLAV", "CLAVINET", "PIANO 5", "GRAND PIANO", "CONCERT PIANO", "ACOUSTIC GUITAR", "SITAR", "KOTO", "HARPSICHORD", "CLAV 3", "XYLOPHONE", "MARIMBA", "VIBES", "GLOCKENSPIEL", "BELL C", "BELLS", "TUBULAR BELLS", "GONG", "KETTLE DRUM", "MID DRUM", "ORIENTAL DRUM", "WOOD", "LATIN DRUM", "CIMBALOM", "SYNTH DRUM", "KICK AND SNARE" },
    { "CLICK ORGAN", "DRAWBAR ORGAN", "E ORGAN 3", "60S ORGAN", "OPTIC", "PIPES 1", "PIPES 3", "PIPES 2", "ANALOG PAD", "SOUNDTRACK", "ICE PAD", "WARM PADS", "CARLOS", "SOFT TOUCH", "PLANETS", "CIRRUS", "ENTRIX", "POLY", "TEXTURES", "ETHEREAL", "AIRY", "BORON", "SCI FI BRASS", "STRINGS C", "STRINGS 3", "STRINGS 2", "STRINGS 7", "FULL STRINGS", "SYNTH ORCHESTRA", "BRASS 1", "BRASS 6", "TRUMPET" } };
void rest (float* values, uint8_t* set) { for (int i : { P_FINE, P_VEL_TIMBRE, P_VEL_LEVEL, P_RELEASE }) { values[i] = kParams[i].def; set[i] = 1; } }
int modelSound (int model, int index, const char** name, float* values, uint8_t* set, uint32_t count)
{
    if (index < 0 || count < P_COUNT) return 0;
    const bool start = index == 0;
    if (model >= 2 && model <= 4)
    {
        if (index > 32) return 0;                       // 0 = START: HARMONICS 50 as ever
        if (name != nullptr) *name = index == 0 ? "START" : kFmNames[model - 2][index - 1];
        if (values == nullptr || set == nullptr) return 1;
        for (int i = P_HARMONICS; i <= P_AUX_MIX; ++i) { values[i] = kParams[i].def; set[i] = 1; }
        values[P_OCTAVE] = 0.0f; set[P_OCTAVE] = 1;
        if (index > 0) values[P_HARMONICS] = (float) (index - 1) / (31.0f * 1.02f);
        rest (values, set); return 1;
    }
    for (const auto& s : kSounds)
    {
        if (s.model != model || index-- > 0) continue;
        if (name != nullptr) *name = s.name;
        if (values == nullptr || set == nullptr) return 1;
        const auto put = [&] (int i, float v) { values[i] = v; set[i] = 1; };
        put (P_HARMONICS, s.H); put (P_TIMBRE, s.T); put (P_MORPH, s.M); put (P_DECAY, s.D); put (P_LPG_COLOUR, s.C); put (P_LPG_MODE, s.G);
        put (P_FM_ENV, s.fe); put (P_TIMBRE_ENV, s.te); put (P_MORPH_ENV, s.me); put (P_AUX_MIX, s.ax); put (P_OCTAVE, s.oc);
        if (! start) put (P_LEVEL, s.lv);              // (START: LEVEL stays the player's)
        rest (values, set); return 1;
    }
    return 0;
}
