# EMBER16

EMBER16 is an independent app for the Pioneer DJ TORAIZ SP-16. It runs from a USB stick, keeps the 1.60 workflow,
and adds new features on top. Nothing on the unit is flashed or replaced.

Website, manual and official downloads: **https://ember16.com**

> **Disclaimer.** EMBER16 is an independent project, not affiliated with, endorsed or supported by Pioneer DJ /
> AlphaTheta. TORAIZ and SP-16 are trademarks of their owners, used only to describe compatibility. EMBER16 is
> provided as is, without warranty; use it at your own risk (GNU AGPL v3, sections 15 and 16). See `DISCLAIMER.md`.

This repository contains no Pioneer software, firmware or artwork. EMBER16 draws its screens with its own artwork
and font (`assets/`).

## What is here

| Folder | What it is |
|---|---|
| `juce/app/` | The app (C++17, JUCE 9) |
| `src/` | C parts of the app: page drawing, project files, audio and MIDI helpers |
| `assets/` | EMBER16's own artwork (SVG, palette, layouts) and the Ember16 Sans font |
| `boot/` | Ember16 boot, the launcher that starts EMBER16 from a stick |
| `toolchain/` | Dockerfiles for the cross compiler (GCC 12 against an eglibc 2.13 armel sysroot, the unit's C library) |
| `tools/` | Scripts the build uses: the asset builder, `make_stick.sh` (puts a release together in a folder) and `release_sign.sh` |

## Building

You need Docker and these sources next to this folder (the versions the releases are built with):

| Source | Version | Where |
|---|---|---|
| JUCE | 9.0.6 | `~/code/juce-9` (https://github.com/juce-framework/JUCE), then `sh juce/patches/apply.sh ~/code/juce-9` |
| Ableton Link | 4.1.1 | `~/code/ableton-link` (https://github.com/Ableton/link) |
| FreeType | 2.13.3 | `~/code/freetype-2.13.3` (https://github.com/freetype/freetype) |

```sh
docker build -t sp16-app-tc:native -f toolchain/Dockerfile.native toolchain   # once
sh juce/build_app.sh          # -> build/sp16-juce-app (the app)
sh tools/assets_build.sh      # -> build/own_assets (the pictures and font; macOS, needs JUCE)
sh boot/build.sh              # -> the launcher programs
sh boot/build_image.sh        # -> build/e16img/autoexec.bin (needs a key you supply, see below)
sh tools/make_stick.sh OUT    # -> the files for a stick
```

EMBER16 2.0 (Linux 6.12, the release): `SP16_PLAT=mainline SP16_ABI=sf612 juce/build_app.sh`, `Engines/<name>/build.sh softfp` for each engine,
`boot/build612.sh`, then `tools/make_release.sh` puts the download together (its head says what it needs). The start menu in it is the shared
[sp16-bootloader](https://github.com/hdslave/sp16-bootloader), its `autoexec.bin` as released. The kernel is built from
https://github.com/labestiaroot/newkernel, branch `tristan/stick-second-partition`; `kernel/SOURCE.txt` in the download names the exact commit.

`autoexec.bin` is the launcher image the stock software runs from a stick. Building it needs a key you supply; the
key is not part of this project.

## Licence

EMBER16 is free software: you can redistribute it and/or modify it under the terms of the GNU Affero General Public
License version 3 (see `LICENSE`). It comes with ABSOLUTELY NO WARRANTY.

Copyright (C) 2026 the EMBER16 authors. Third-party code and its licences: `THIRD_PARTY.md`. The artwork in `assets/`
is under CC BY-SA 4.0 and the font under the SIL OFL 1.1 (`assets/LICENSE.md`).

The AGPL requires a redistributed version to keep all copyright and licence notices and to mark its changes. The
EMBER16 name and logo identify the official builds: please do not use them for another version (`TRADEMARKS.md`).

## Official builds

Every released build names the commit it was built from in its version (1.2.0+<commit>, shown in the boot menu and on
UTILITY > SYSTEM > APPS > ABOUT) and in the release notes. Release tags are signed, and each release has a signed
`SHA256SUMS`: `VERIFY.md` shows how to check a download.
