// The factory sounds. Order = the PRESET value: APPEND ONLY (projects store the number). group: the picture and the list's
// heading (0 STRING 1 WOOD 2 GLASS 3 METAL 4 SKIN). LEVEL makes them equally loud (tools/elements_render.sh levels).
// name, short, group | hard geom bright damp space | mallet strike pos model | bow bowT blow flow blowT contour | oct level press | squeeze (st) glide (ms) impact range (st) size (cm) | body click drop (st) time (ms) drive sub
struct Preset { const char* name; const char* value; int group; float hard, geom, bright, damp, space, mallet, strike, pos; int model; float bow, bowT, blow, flow, blowT, contour; float oct, level; int press; float squeeze = 0, glide = 40, impact = 0, range = 12, size = 13; int body = 0; float click = 0, drop = 0, dropMs = 40, drive = 0, sub = 0; };
const Preset kPresets[] = {
    { "NYLON STRING", "NYLON", 0, 0.47f, 0.17f, 0.90f, 0.50f, .30f, 0.54f, 0.60f, 0.13f, 1, 0, .5f, 0, .5f, .5f, .8f, 0, 0.36f, 0 },
    { "HARP", "HARP", 0, 0.38f, 0.28f, 0.20f, 0.90f, .60f, 0.63f, 0.45f, 0.30f, 1, 0, .5f, 0, .5f, .5f, .8f, 0, 0.29f, 0 },
    { "KOTO", "KOTO", 0, 0.40f, 0.25f, 0.50f, 0.60f, .35f, 0.23f, 0.78f, 0.11f, 1, 0, .5f, 0, .5f, .5f, .8f, 0, 0.59f, 0 },
    { "DULCIMER", "DULCIMER", 0, 0.42f, 0.14f, 0.55f, 0.80f, .50f, 0.39f, 0.60f, 0.15f, 1, 0, .5f, 0, .5f, .5f, .8f, 0, 0.21f, 0 },
    { "BOWED STRING", "BOWED", 0, .50f, 0.25f, 0.51f, 0.68f, .55f, .50f, .00f, 0.07f, 1, 0.94f, 0.90f, 0, .5f, .5f, 0.77f, 0, 0.25f, 2 },
    { "MARIMBA", "MARIMBA", 1, 0.49f, 0.5f, 0.48f, 0.52f, 0.3f, 0.45f, 0.5f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, 0, 0.56f, 0, 0, 40, 0, 12, 13, 1, 0.0f, 0.0f, 40, 0.0f, 0.0f },
    { "KALIMBA", "KALIMBA", 1, 0.70f, 0.5f, 0.35f, 0.42f, 0.35f, 0.65f, 0.5f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, 0, 0.62f, 0, 0, 40, 0, 12, 13, 2, 0.0f, 0.0f, 40, 0.0f, 0.0f },
    { "WOOD BLOCK", "WOODBLK", 1, 0.80f, 0.5f, 0.66f, 0.55f, 0.10f, 0.14f, 0.60f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, 2, 0.70f, 0, 0, 40, 0, 12, 13, 3, 0.0f, 0.0f, 40, 0.0f, 0.0f },
    { "LOG DRUM", "LOG DRUM", 1, 0.45f, 0.50f, 0.75f, 0.50f, 0.0f, 0.0f, 0.5f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, -2, 0.53f, 0, 0, 40, 0, 12, 13, 0, 0.70f, 7.00f, 25, 0.20f, 0.10f },
    { "PAN PIPE", "PAN PIPE", 1, .50f, 0.24f, 0.21f, 0.45f, .50f, .50f, .00f, 0.50f, 1, 0, .5f, 0.57f, 1.00f, 0.23f, 0.95f, 0, 0.14f, 3 },
    { "GLASS BELLS", "GLASS", 2, 0.55f, 0.5f, 0.55f, 0.50f, 0.65f, 0.50f, 0.5f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, 0, 0.39f, 0, 0, 40, 0, 12, 13, 5, 0.0f, 0.0f, 40, 0.0f, 0.0f },
    { "MUSIC BOX", "MUSIC BX", 2, 0.55f, 0.5f, 0.65f, 0.55f, 0.45f, 0.50f, 0.5f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, 1, 0.40f, 0, 0, 40, 0, 12, 13, 6, 0.0f, 0.0f, 40, 0.0f, 0.0f },
    { "ICICLES", "ICICLES", 2, 0.95f, 0.5f, 0.5f, 0.5f, 0.6f, 0.5f, 0.5f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, 1, 0.72f, 0, 0, 40, 0, 12, 13, 7, 0.0f, 0.0f, 40, 0.0f, 0.0f },
    { "BOWED GLASS", "BOWED GL", 2, 0.50f, 0.45f, 0.60f, 0.74f, 0.70f, .50f, .00f, 0.35f, 0, 0.75f, 0.60f, 0, .5f, .5f, 0.92f, 0, 0.29f, 2 },
    { "VIBES", "VIBES", 3, 0.52f, 0.5f, 0.58f, 0.48f, 0.5f, 0.40f, 0.5f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, 0, 0.51f, 0, 0, 40, 0, 12, 13, 8, 0.0f, 0.0f, 40, 0.0f, 0.0f },
    { "TEMPLE BELL", "TEMPLE", 3, 0.6f, 0.5f, 0.5f, 0.5f, 0.7f, 0.5f, 0.5f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, -1, 0.34f, 0, 0, 40, 0, 12, 13, 9, 0.0f, 0.0f, 40, 0.0f, 0.0f },
    { "GONG", "GONG", 3, 0.36f, 0.5f, 0.60f, 0.55f, 0.75f, 0.60f, 0.5f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, -1, 0.51f, 0, 0, 40, 0, 12, 13, 10, 0.0f, 0.0f, 40, 0.0f, 0.0f },
    { "STEEL PAN", "STEEL P", 3, 0.80f, 0.5f, 0.35f, 0.58f, 0.4f, 0.40f, 0.5f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, 0, 0.58f, 0, 0, 40, 0, 12, 13, 11, 0.0f, 0.0f, 40, 0.0f, 0.0f },
    { "TOM", "TOM", 4, 0.52f, 0.5f, 0.65f, 0.50f, 0.25f, 0.60f, 0.6f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, -1, 0.46f, 0, 0, 40, 0, 12, 13, 12, 0.0f, 3.00f, 35, 0.1f, 0.0f },
    { "HAND DRUM", "HAND DR", 4, 0.45f, 0.5f, 0.52f, 0.49f, 0.3f, 0.75f, 0.6f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, -1, 0.45f, 4, 0, 40, 0, 12, 13, 13, 0.0f, 1.50f, 35, 0.0f, 0.0f },
    { "TABLA", "TABLA", 4, 0.7f, 0.5f, 0.5f, 0.5f, 0.3f, 0.5f, 0.6f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, 0, 0.42f, 5, 0, 40, 0, 12, 13, 14, 0.0f, 0.6f, 25, 0.0f, 0.0f },
    { "MOON DRUM", "MOON DR", 4, 0.36f, 0.5f, 0.58f, 0.52f, 0.55f, 0.60f, 0.6f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, -2, 0.37f, 0, 0, 40, 0, 12, 13, 15, 0.0f, 2.00f, 100, 0.1f, 0.40f },
    // the Yoruba talking drum: a small hourglass drum hit with a curved stick; the arm squeezes its cords and the tone climbs
    { "GANGAN",        "GANGAN",   4, 0.37295f, 0.06639f, 0.24097f, 0.47181f, 0.05788f, 0.42529f, 0.97340f, 0.37843f, 0, 0, .5f, 0, .5f, .5f, .8f, -1, 0.19f, 5, 0, 30, 0.58705f, 17, 17 },
    { "KANANGO",       "KANANGO",  4, 0.37295f, 0.06639f, 0.24097f, 0.47181f, 0.05788f, 0.42529f, 0.97340f, 0.37843f, 0, 0, .5f, 0, .5f, .5f, .8f, -1, 0.20f, 5, 0, 25, 0.58705f, 12, 13 },      // the smallest of the family
    { "IYA ILU",       "IYA ILU",  4, 0.37295f, 0.06639f, 0.24097f, 0.47181f, 0.05788f, 0.42529f, 0.97340f, 0.37843f, 0, 0, .5f, 0, .5f, .5f, .8f, -1, 0.18f, 5, 0, 40, 0.58705f, 17, 26 },     // the mother drum
    { "SLIT DRUM", "SLIT DR", 1, 0.40f, 0.5f, 0.62f, 0.45f, 0.25f, 0.40f, 0.55f, 0.0f, 3, 0, .5f, 0, .5f, .5f, .8f, -1, 0.40f, 0, 0, 40, 0, 12, 13, 4, 0.0f, 0.0f, 40, 0.0f, 0.0f },
};
constexpr int kPresetCount = (int) (sizeof kPresets / sizeof kPresets[0]);
