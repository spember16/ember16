# EMBER16 on the DJS-1000: hand-over to Commit Collective

Status 2026-12-19. This is for the DJS owners who offered to own the DJS side of EMBER16: Commit Collective, the authors
of the DJS-1000 emulator. Read it with `docs/DJS_PORT_PLAN.md`. The plan has the facts and their sources. This file says
who owns what and how the code is split.

## Setup

- **Where the code lives:** Commit Collective works in a fork of this repository (`spember16/ember16`, AGPL-3.0).
  - The DJS work happens on a `djs` branch, merged both ways: `main` goes into `djs` regularly, and finished DJS
    layers come back into `main`.
  - The DJS layer builds and runs from this public tree alone.
- **Licences:**
  - EMBER16 is AGPL-3.0. Contributions are AGPL-3.0.
  - The emulator (GPL-2.0) is a test tool only. It isn't linked into or shipped with EMBER16.
  - Code taken from freesp16 or DriftOS (AGPL-3.0; the freesp16 boot menu is GPL-3.0) may be combined, as GPLv3 §13 /
    AGPLv3 §13 allow. Keep its notice, name the source commit, and list it in `THIRD_PARTY.md`.
  - No Pioneer files, keys, decrypted firmware, addresses or personal details go in the repository.

## What is done

| Done | Where |
|---|---|
| Port plan: hardware comparison, boot route, per-layer work, risks, phases | `docs/DJS_PORT_PLAN.md` |
| A read-only capture kit for a DJS owner, tested in the emulator | `tools/djs_capture/` |
| An unchanged EMBER16 SP-16 build started in the emulator on DJS 1.22. It drew and read the panel; audio, the panel map and the skin are missing (plan §3.0) | test only, no code |
| The hardware boundary `src/plat/` (plat_panel, plat_audio, plat_display, plat_storage, plat_board, plat_midi, plat_gpio, plat_dsf, plat_power), with a `stock` (Linux 3.0.101) and a `mainline` (Linux 6.12) backend | `src/plat/` |
| A first test build for a real unit: `SP16_UNIT=djs1000` (panel read-only, no sound, stock kernel only) and its kit | `docs/DJS_TEST.md`, `tools/djs_test/` |
| EMBER16's own UI assets (OWN mode, no `/root/gui`) | in progress; published when complete |

**Note:** `src/plat/` is in this tree, but the public `src/panel.c`, `src/audio.c` and `juce/app/` don't use it yet.
The next EMBER16 source refresh switches them over. Until then, `src/plat/` is the reference for the seams below.

## Who owns what

**DJS-specific: Commit Collective's to own**
- **The DJS platform layer** `src/plat/djs/`: panel transport, audio device names and formats, board identity, storage,
  power / standby.
- **The DJS panel profile:**
  - the RX field map and the TX lamp map;
  - the mute / standby bits;
  - the DJS pad routine;
  - the calibration file names.
- **The DJS control bindings** (`juce/app/units/djs1000/`): TEMPO / RANGE / RESET, NUDGE, SYNC, MASTER, FX ON / LEVEL,
  FX SELECT, PROJECT, SAMPLING, HOT SLICE. They call shared app functions.
- **The DJS's extra pictures** (plan §3.5 item 4), drawn in EMBER16's OWN style so they live in the shared asset set.
- **Testing on a real unit**, and keeping the emulator's DJS profile in step with the unit.
- **The DJS user docs and package.**

**Shared: owned by EMBER16, used by both units**
- The engine: sequencer, sampler, FX, mixer, MIDI, sync receive, project / sidecar format.
- The pages and the UI shell (800 × 480 on both units).
- OWN assets and themes.
- Frame building and CRC (`src/panel.c` core), the ALSA writer core (`src/audio.c`), and thread roles
  (`src/threads.c`).
- The boot contract (`boot/BOOT-CONTRACT.md`), so one stick and boot menu serve both units.

**Shared but new.** Whoever needs these first writes them, and the other reviews:
- Pro DJ Link **master** (send);
- the HOT SLICE pad mode;
- a Performance FX bus.

## How the code is split (seams, not finished DJS code)

Most DJS facts are confirmed in the emulator only. So the first deliverable is **the seams**: interfaces with an SP-16
implementation that stays byte-identical, and a DJS implementation behind a build flag. Code that depends on unconfirmed
facts stays inside `src/plat/djs/` and `units/djs1000/`.

### 1. A unit flag, at compile time

`SP16_PLAT=stock|mainline` picks the kernel backend (`src/plat/plat.h`). Add a second switch for the unit:

```
SP16_UNIT=sp16        (default; the SP-16 build stays byte-identical)
SP16_UNIT=djs1000     needs SP16_PLAT=stock (no 6.12 path for the DJS; plat.h refuses the other combination)
```

- `juce/build_app.sh` passes `-DSP16_UNIT=$SP16_UNIT`. The DJS build is a **separate binary**
  (`build/ember16-djs1000`).
- Two binaries keep the SP-16's per-frame paths free of branches and its build unchanged.
- At start, the app checks `BOOTMENU_UNIT` against its build and exits with a clear message on a mismatch.

### 2. `src/plat/djs/`: the platform backend

These are the same headers as `src/plat/stock/`, selected in each `plat_*.h` by `SP16_UNIT`:

| Header | DJS content |
|---|---|
| `plat_panel_djs.h` | same node and ioctls; **take over a running 2 ms link as it is**; 2 ms paced reader; leave the link running on exit; standby = TX 0x6c bit 1 |
| `plat_audio_djs.h` | `PLAT_PCM_MAIN "hw:ak4452audio,1"`, 2 ch S24_LE; `PLAT_PCM_PHONES` / `_LINE_IN "hw:ak4452audio,0"`; **no `PLAT_PCM_LOOP`**; card id `ak4452` only |
| `plat_display_djs.h` | as stock; GPU off by default until it has run on a unit |
| `plat_board_djs.h` | unit marker `/root/pdj/EP113_Main_R`; release file as stock |
| `plat_storage_djs.h` | as stock |
| `plat_dsf_djs.h`, `plat_gpio_djs.h` | **empty**: no filter DAC, and no GPIO writes until a unit shows the lines |
| `plat_midi_djs.h` | DIN as stock; USB-B is a MIDI gadget (`/proc/g_midi`) |

### 3. A panel profile: the new seam in shared code

```c
/* src/panel_profile.h (new, shared): what differs between the units' frames */
typedef struct {
    int le_words;                                  /* 0 = big-endian (SP-16), 1 = little-endian (DJS) */
    const panel_btn_t *buttons; int nbuttons;      /* name, byte, bit (DJS: bytes 1-6) */
    int enc[6], selector;                          /* offsets of the 16-bit counters */
    int pad_force, pad_contact;                    /* first word of each set of 16, -1 = none */
    int touch_x, touch_y;
    int pot_phones, pot_fx, pot_master, pot_cutoff;    /* -1 = not on this unit */
    int tempo_ref, tempo_wiper;                    /* -1 = no slider */
    const lamp_map_t *lamps;                       /* mono lamps: SP-16 on/dim bits, DJS 2-bit fields */
    int mute_byte, mute_bit, standby_byte, standby_bit, brightness_byte;
    const char *pad_cal_file, *touch_cal_file;     /* /root/data/... */
} panel_profile_t;
extern const panel_profile_t panel_profile;        /* src/plat/<unit>/panel_profile_<unit>.c */
```

- `panel.c` keeps the CRC, the threads, the encoder deltas and the lamp state, and reads offsets from `panel_profile`.
- The SP-16 profile is today's table, moved as it is (its frames must decode bit-identically).
- The DJS adds button names (`"tempo_reset"`, `"sync"`, `"nudge_plus"`, …). Shared code ignores them unless a unit
  section binds them.
- `src/padsense.h` gets a profile hook for the DJS pad routine.

### 4. Audio format seam

- `PLAT_PCM_MAIN_CH` / `PLAT_PCM_MAIN_FMT` select a second MAIN writer (2 ch S24) in `src/audio.c`.
- `audio.c` calls `panel_outputs_live(1)` after the first MAIN period and `panel_outputs_live(0)` before it stops.
  The panel profile maps that to the unit's mute bit. The SP-16 behaviour doesn't change.

### 5. Unit sections and capabilities

- `juce/app/units/djs1000/DjsSection.h` is DJS-only UI-thread code. It:
  - takes the DJS-only controls;
  - calls shared functions (tempo bend, nudge, sync on / off, master FX bypass / mix, open PROJECT / SAMPLING);
  - draws nothing itself.
- Shared code never includes it. The shell holds it behind one pointer that is compiled in only for
  `SP16_UNIT=djs1000`.
- Missing features (analog filter, OUT 3–8, TRACK key) hide through a **capabilities** struct (`unit_caps.has_filter`,
  `.out_pairs`, `.has_track_key`, …) that pages read. Pages never test the unit name.

### 6. Assets

The DJS build runs **OWN mode only**. `/root/gui` is never read: `skin_init`, the `LS_*` CSVs and the stock-GUI copy are
compiled out for `SP16_UNIT=djs1000`. The DJS's own `PP_*` skin is never used.

## Build, run in the emulator, test

**Build**
- `SP16_UNIT=djs1000 sh juce/build_app.sh` makes `build/ember16-djs1000` (once the seams exist).
- The SP-16 build must stay byte-identical. Compare it after every change.
- Toolchain: `toolchain/Dockerfile.native`. See README "Building".

**Run in the DJS emulator** (commit-collective/djs1000-emulator, firmware 1.22)
1. Put the freesp16 boot menu's `autoexec.bin` in the unit's `usb/` folder. Put the app in `usb/apps/ember16/` with an
   `app.ini` (`name=EMBER16`, `run_from=ram`).
2. For scripted runs, add a `bootmenu.conf` with `default=ember16` and `timeout=2`.
3. Run `python3 start.py --no-deck`, then `python3 tools/shot.py out.png`. The app's log is `usb/bootmenu.log`.
4. With the deck (`python3 start.py`), its controls feed the DJS frame.

**Tests**
- Unit tests, including a new panel-profile test: SP-16 frames decode as before, and frames from the capture kit decode
  in the checklist order.
- An emulator smoke test: boot, first screen, every button, audio blocks > 0, no `ak4458audio` open. DriftOS's
  `scripts/emu-smoke.sh` shows one way to do it.
- On a unit: the capture kit first, then the phase 2 sessions (plan §5).

## Open questions for Commit Collective

1. **Panel on hardware:** does a reader that only `read()`s get frames while the boot menu's 2 ms link runs? The
   emulator gives each process its own link with the timer off, so the kit could only record after starting the link
   itself (`panel_setup=1`).
2. **Mute timing:** on the unit, how long after clearing TX 0x6c bit 0 do the outputs open? Is there a pop if MAIN
   starts before?
3. **OUTPUT 2:** which board line switches MASTER / INPUT THRU, and is it safe to drive from an app?
4. **Pads:** is the second pad word really "contact > 59"? What force gives the first sound on a real pad?
5. **GPU:** does GL ES to fb run for a program the boot menu started on your unit?
6. **Project files:** does stock EP113 open an EMBER16 `.prj` (with FX2, OUT 3–8 settings, the sidecar beside it)
   without a crash?
7. **HOT SLICE and the Performance FX:** do you want stock DJS behaviour, or EMBER16's take (plan §3.4)?
8. **Pro DJ Link master:** would you own the send side?

## Still to decide (EMBER16 maintainers)

- Who may push to the `djs` branch: fork + pull requests, or write access to the branch.
- How often `main` goes into `djs`, and who reviews DJS pull requests into `main`.
- Whether the DJS build ships in EMBER16's releases or Commit Collective's.
