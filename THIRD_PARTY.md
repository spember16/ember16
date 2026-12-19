# Third-party code

| Component | Used for | Licence | Where |
|---|---|---|---|
| JUCE 9.0.6 | App framework | AGPLv3 (chosen from JUCE's dual licence) | fetched at build time, patch in `juce/patches/` |
| Ableton Link 4.1.1 | Tempo sync over the network | GPLv2 or later | fetched at build time; `juce/linkfix/` overrides one header |
| FreeType 2.13.3 | Font rendering | FreeType Licence (FTL) | fetched at build time, linked statically |
| CLAP headers | PLUGIN tracks (CLAP instruments) | MIT, `juce/app/plugin/clap/LICENSE` | `juce/app/plugin/clap/` |
| freesp16 plug-in SDK screen extension | PLUGIN track screens | MIT, `juce/app/plugin/sixteen/LICENSE-freesp16-sdk.txt` | `juce/app/plugin/sixteen/` |
| Melodee screen extension | PLUGIN track screens | MIT, `juce/app/plugin/sixteen/LICENSE-melodee-screen.txt` | `juce/app/plugin/sixteen/` |
| The MIDI Guide (pencilresearch/midi) | SYNTH button data, shipped on the stick | CC BY-SA 4.0 | not in this repository |

The stock 1.60 software is not included. Pages, workflow and sound behaviour that match stock were rebuilt from
observing the unit; comments mark what matches stock and how it was checked.

## Contributors

- hdslave: touch-draggable EQ handles, PLUGIN tracks (CLAP hosting).
- labestiaroot: testing and contributions to the 1.0 release.

## DJS-1000 port: sources and thanks

No code from these projects is included. Their documentation and test tools are what the DJS-1000 plan
(`docs/DJS_PORT_PLAN.md`) and capture kit (`tools/djs_capture/`) are built on:

- Commit Collective: the DJS-1000 emulator (github.com/commit-collective/djs1000-emulator, GPL-2.0): the DJS panel
  protocol, audio and update-format notes, and the test bench.
- The freesp16 project: the boot menu (GPL-3.0) that runs on both units, and the first DJS-1000 app port (PR #32).
- DriftOS (hdslave, AGPL-3.0): the DJS-1000 profile notes.
