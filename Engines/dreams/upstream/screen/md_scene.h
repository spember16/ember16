/* SPDX-License-Identifier: GPL-3.0-only */
/* mutable-dreams-clap: the six-window screen's scene engine (no CLAP, no firmware): one living scene per Biome family,
 * painted procedurally at 390 x 143 "art pixels" (2 screen pixels each), as mock/art.py + mock/scenes.py do.
 *
 *   sc_scene_make   a family + one Biome's own variation (time of day, weather, season, landform seed)
 *   sc_paint        the static background (sky, sun, ridges, props, water or ground) in a range of columns
 *   sc_creature     one track's creature (A's 17), glowing / rippling with `on` (0..1)
 *
 * Pixels are 0x00RRGGBB. All drawing is clipped to the canvas' clip rectangle and grows its touched box. */
#pragma once
#include <stdint.h>

#define SC_AW 390
#define SC_AH 143
#define SC_FAMILIES 25
#define SC_CREATURES 17

typedef struct {
    uint32_t *px;
    int w, h;
    int cx0, cy0, cx1, cy1;            /* clip, exclusive right / bottom */
    int bx0, by0, bx1, by1;            /* the box touched since sc_box_reset (exclusive) */
} sc_canvas_t;

typedef struct {
    int fam;                           /* index into the 25 families */
    uint32_t seed;                     /* landform and props */
    int tod, weather, season;          /* the Biome's variation */
    uint32_t sky[4], hills[3], ground, water, mist, ink, accent, leaf;
    int has_water, has_mist;
    int wl_y;                          /* the waterline / horizon (art px) */
    int has_sun, sun_x, sun_y, sun_r;  /* art px */
    uint32_t sun_c, sun_glow;
    int stars;
    uint32_t props;
    int ridge_amp;                     /* % */
    uint8_t creatures[6];              /* the family's own creature per track */
    uint16_t tone[256];                /* the tonal curve on the background: gain x256 by luma (sc_scene_make) */
    int tone_sat;                      /* and its colour: x256 away from the grey (256 = as it was) */
} sc_scene_t;

enum { SC_TOD_OWN, SC_TOD_DAWN, SC_TOD_DAY, SC_TOD_DUSK, SC_TOD_NIGHT };
enum { SC_WX_CLEAR, SC_WX_MIST, SC_WX_RAIN, SC_WX_SNOW, SC_WX_SPARKLE };
enum { SC_SEASON_SUMMER, SC_SEASON_SPRING, SC_SEASON_AUTUMN, SC_SEASON_WINTER };

int sc_family_by_name(const char *name);           /* -1: not one of the 25 */
const char *sc_family_name(int fam);
const char *sc_creature_name(int kind);

/* fam: 0..24; biome: the firmware's id; pos: its place in the family's wheel order (neighbours never share a sky);
 * seed: the Biome's own seed (md_biome_card_info) */
void sc_scene_make(sc_scene_t *s, int fam, int biome, int pos, uint32_t seed);
void sc_paint(sc_canvas_t *c, const sc_scene_t *s, int x0, int x1);

/* the creature of track `track` (0..5) playing sound model `model` (0..23: the firmware's MD_KICK ..), by its role,
 * kept to the family's own creatures where one fits */
int sc_creature_kind(const sc_scene_t *s, int track, int model, uint32_t used);   /* used: kinds taken by other tracks */
void sc_creature_place(const sc_scene_t *s, int track, int kind, int x, int *y);
void sc_creature(sc_canvas_t *c, const sc_scene_t *s, int kind, int x, int y, uint32_t tc, float on, float size, int seed);

void sc_box_reset(sc_canvas_t *c);
uint32_t sc_tone(const sc_scene_t *s, uint32_t c);   /* a colour through the scene's tonal curve (as sc_paint leaves it) */
uint32_t sc_mix(uint32_t a, uint32_t b, float t);
