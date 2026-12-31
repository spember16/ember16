# From DriftOS

The project reader (`services/store`) and the SP-16 project exporter (`services/interop/sp16`, `services/universal/sp16app`) of
[DriftOS](https://github.com/hdslave/DriftOS), with what they need, code unchanged, from commit `8bbc6d8` (2026-12-30).
Copyright (C) hdslave and the DriftOS contributors, AGPL-3.0-only (`LICENSE`).

EMBER16 uses it to open DriftOS projects: `lib/driftread` is EMBER16's own code around it. DriftOS's file layer (`base/os`) is
only here as headers: `lib/driftread/DriftFiles.cpp` takes its place and can only read.
