# EMBER16

EMBER16 is an independent app for the Pioneer DJ TORAIZ SP-16. It runs from a USB stick, keeps the stock 1.60 look
and workflow, and adds new features on top. Nothing on the unit is flashed or replaced.

Website, manual and downloads: **https://ember16.com**

EMBER16 is not made, sold or endorsed by Pioneer DJ or AlphaTheta. TORAIZ, SP-16 and Pioneer DJ are trademarks of
their owners. This repository contains no Pioneer software, firmware or artwork: on the unit, the app reads the
stock skin from the unit's own storage at run time.

## What is here

| Folder | What it is |
|---|---|
| `juce/app/` | The app (C++17, JUCE 9) |
| `src/` | C parts of the app: drawing of the stock-style pages, project files, audio and MIDI helpers |
| `boot/` | Ember16 boot, the launcher that starts EMBER16 from a stick (our own, clean-room) |
| `toolchain/` | Dockerfiles for the cross compiler (GCC 12 against an eglibc 2.13 armel sysroot, the unit's C library) |
| `tools/` | Scripts the build uses, and `make_stick.sh`, which puts a release together in a folder |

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
sh boot/build.sh              # -> the launcher programs
E16_KEYFILE=/path/outside/repo/aes256.key sh boot/build_image.sh   # -> build/e16img/autoexec.bin
sh tools/make_stick.sh OUT    # -> the files for a stick
```

`autoexec.bin` is the launcher image the stock software runs from a stick. It is encrypted with the key of the
unit's update mechanism, which is not part of this repository; the build reads it from a file you provide.

## Licence

EMBER16 is free software: you can redistribute it and/or modify it under the terms of the GNU Affero General Public
License version 3 (see `LICENSE`). It comes with ABSOLUTELY NO WARRANTY.

Copyright (C) 2026 the EMBER16 authors. Third-party code and its licences: `THIRD_PARTY.md`.

Every released build names the commit it was built from in its version (1.0.0+<commit>, shown in the boot menu and on the ABOUT page) and in the release notes.
