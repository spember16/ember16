# Third-party code

| Component | Used for | Licence | Where |
|---|---|---|---|
| JUCE 9.0.6 | App framework | AGPLv3 (chosen from JUCE's dual licence) | fetched at build time, patch in `juce/patches/` |
| Ableton Link 4.1.1 | Tempo sync over the network | GPLv2 or later | fetched at build time; `juce/linkfix/` overrides one header |
| FreeType 2.13.3 | Font rendering | FreeType Licence (FTL) | fetched at build time, linked statically |
| CLAP headers | PLUGIN tracks (CLAP instruments) | MIT, `juce/app/plugin/clap/LICENSE` | `juce/app/plugin/clap/` |
| freesp16 plug-in SDK screen extension | PLUGIN track screens | MIT, `juce/app/plugin/sixteen/LICENSE-freesp16-sdk.txt` | `juce/app/plugin/sixteen/` |
| Melodee screen extension | PLUGIN track screens | MIT, `juce/app/plugin/sixteen/LICENSE-melodee-screen.txt` | `juce/app/plugin/sixteen/` |
| Jost (The Jost Project Authors) | Ember16 Sans, a modified version of Jost | SIL Open Font License 1.1, `assets/font/OFL.txt` | `assets/font/` |
| Barlow Semi Condensed SemiBold (The Barlow Project Authors) | The text on Push 2's screen, pre-rasterised in `juce/app/push/PushFontData.h` | SIL Open Font License 1.1, `assets/font/OFL-Barlow.txt` | `assets/font/` |
| The MIDI Guide (pencilresearch/midi) | SYNTH button data, shipped on the stick | CC BY-SA 4.0 | not in this repository |
| DriftOS (hdslave), commit dbbe6107: `src/dsp/Loudness.{h,cpp}`, the whole-signal part of `src/engine/mix/StereoImage.{h,cpp}` | MASTER page loudness meter: BS.1770 K-weighting, Annex 2 true peak, gated integrated loudness, correlation and mono loss; MAXIMIZER TARGET loudness | AGPL-3.0-only (same as EMBER16) | ported to C++17 in `juce/app/fx/Loudness.h` (changes listed in its header) |
| DriftOS (hdslave), commit dbbe6107: `src/fx/effects/StereoImager.{h,cpp}` | IMAGER's WIDTH and BALANCE laws and the mono-low-end idea | AGPL-3.0-only | `juce/app/fx/ours/Imager.h` (crossover rewritten: L and R split separately) |
| DriftOS (hdslave and contributors), commit 8bbc6d8: `src/services/store`, `src/services/interop/sp16`, `src/services/universal/sp16app` and what they need | OPEN of DriftOS projects: its project reader and SP-16 project exporter | AGPL-3.0-only, `lib/driftos/LICENSE` | `lib/driftos/` (code unchanged), used by `lib/driftread/` |
| sp16-bootloader 4 (hdslave and contributors), commit 82741c5 | The start menu, `autoexec.bin` in the download, as released | AGPL-3.0-only | not in this repository: https://github.com/hdslave/sp16-bootloader |
| hiir (Laurent de Soras), polyphase IIR halfband designer | TAPE (saturate) 2X oversampling coefficients | WTFPL | design formulas re-derived in `juce/app/fx/ours/Saturate.h` |
| Airwindows (Chris Johnson), commit 2b01569f: Air4, DeBess, Acceleration2, BassKit, Gatelope, Galactic | The AIRWINDOWS effect set (AIR, DE-ESSER, SOFT HIGHS, SUB BASS, FILTER GATE, FREEZE VERB), loaded from its own folder | MIT, `Engines/airwindows/LICENSE` | `Engines/airwindows/` (ported in `aw_dsp.h`; unmodified originals for the tests in `upstream/`) |
| Plaits (Emilie Gillet, Mutable Instruments), eurorack f4cfa76, stmlib d18def8 | The PLAITS instrument, loaded at run time | MIT, `Engines/plaits/LICENSE` | `Engines/plaits/` |
| Elements (Emilie Gillet, Mutable Instruments), with stmlib | The ELEMENTS instrument, loaded at run time | MIT, `Engines/elements/LICENSE` | `Engines/elements/` |
| Rings and Clouds (Emilie Gillet, Mutable Instruments), with stmlib | The effects in the RINGS set, loaded at run time | MIT, `Engines/rings/LICENSE` | `Engines/rings/` |
| Mutable Dreams 2.5 (Kid Bunka), commit 473862a, with Plaits, Rings, Elements, Grids and stmlib (Emilie Gillet, Mutable Instruments) | The DREAMS instrument, loaded at run time | GPL-3.0-only as a whole, `Engines/dreams/LICENSE`, `Engines/dreams/COPYING`; parts MIT and GPL-3.0-or-later | `Engines/dreams/` |

"Mutable Instruments", "Plaits", "Elements", "Rings", "Clouds" and "Mutable Dreams" are names of their owners; EMBER16's ports are not made or endorsed by them.

EMBER16's own artwork (`assets/`, except the fonts) is under CC BY-SA 4.0 (`assets/LICENSE.md`); attribution:
"EMBER16 UI assets, the EMBER16 project".

The stock 1.60 software is not included. Workflow and sound behaviour that match stock were rebuilt from observing
the unit.

## Contributors and thanks

- hdslave: PLUGIN tracks (CLAP hosting).
- Emilie Gillet (Mutable Instruments): Plaits, Elements, Rings and Clouds, the heart of PLAITS, ELEMENTS, the RINGS effects and DREAMS' voices.
- Kid Bunka and the Mutable Dreams contributors: Mutable Dreams, the instrument behind DREAMS.
- labestiaroot: testing and contributions to the 1.0 release.
- cubiq4: a detailed bug report (December 2026).
- DriftOS: workflow ideas (silent track select), project compatibility between the two apps, the code that reads its
  projects, and the loudness / stereo
  measuring code behind the MASTER page (table above).
