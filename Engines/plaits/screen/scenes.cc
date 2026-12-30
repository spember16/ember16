// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// Which scene each PLAITS model shows, in the models' order (kModelNames in ../plaits_e16.cc). nullptr = the shared
// lantern (scenes/fallback.cc). To add or drop a scene: its file in scenes/, one extern and one line here.
#include "scene.h"

namespace nl
{
extern const Scene kLighthouse, kSeaSerpent, kBellTower, kNightTrain, kRobot, kWisp, kNorthernLights, kBlockHopper,
                   kTwoCats, kFoldingBat, kPlanetMoon, kSnowFox, kCandleShelf, kRollingWaves, kLitWindows, kFrog,
                   kFireflies, kWaterfall, kCampfire, kLanternRope, kCrystalCave, kSlime, kHedgehog, kClam, kTelevision;

static const Scene* const kTable[25] = {
    &kLighthouse,      // VA VCF
    &kSeaSerpent,      // PHASE DIST
    &kBellTower,       // 6-OP FM 1
    &kNightTrain,      // 6-OP FM 2
    &kRobot,           // 6-OP FM 3
    &kWisp,            // WAVE TERRAIN
    &kNorthernLights,  // STRING MACHINE
    &kBlockHopper,     // CHIPTUNE
    &kTwoCats,         // VIRTUAL ANALOG
    &kFoldingBat,      // WAVESHAPING
    &kPlanetMoon,      // 2-OP FM
    &kSnowFox,         // GRANULAR
    &kCandleShelf,     // ADDITIVE
    &kRollingWaves,    // WAVETABLE
    &kLitWindows,      // CHORDS
    &kFrog,            // SPEECH
    &kFireflies,       // SWARM
    &kWaterfall,       // FILTERED NOISE
    &kCampfire,        // PARTICLES
    &kLanternRope,     // STRING
    &kCrystalCave,     // MODAL
    &kSlime,           // BASS DRUM
    &kHedgehog,        // SNARE DRUM
    &kClam,            // HI-HAT
    &kTelevision       // NOISE (ours)
};
const Scene* sceneOf (int model) { return model >= 0 && model < 25 && kTable[model] != nullptr ? kTable[model] : &kFallback; }
}
