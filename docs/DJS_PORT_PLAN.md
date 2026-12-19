# EMBER16 on the Pioneer DJS-1000: port plan

Status 2026-12-19. **Research and plan only.** No DJS-1000 unit was used. Who does what, and how the code is split, is
in `docs/DJS_HANDOFF.md`.

**Verdict: feasible, and smaller than it looks.**
- The DJS-1000 is the SP-16's board with a different front panel and fewer audio outputs.
- The USB-stick route EMBER16 already uses works on the DJS unchanged: the same USB hook, the same key, the same
  community boot menu.
- EMBER16's SP-16 build already starts and draws in a DJS emulator.
- The work is three things:
  - a DJS panel map;
  - a stereo audio backend;
  - EMBER16's own assets, because the DJS's skin is not the SP-16's.

The hardest part is not code. It is getting hardware time for phases 2 and 3.

Evidence words: **CONFIRMED** (with the source), **ASSUMED** (not checked; the reason is given). "The emulator" means
Commit Collective's DJS-1000 emulator, which runs the real firmware 1.22 under QEMU user mode. Emulator results are not
hardware results.

## Sources (all public)

| Short name | What | Licence |
|---|---|---|
| **CC-emu** | [commit-collective/djs1000-emulator](https://github.com/commit-collective/djs1000-emulator): `docs/emulation.md`, `docs/panel-protocol.md`, `docs/update-format.md`, `shim/djsdev.c`. Its docs were read at `fbcf866` (2026-12-18); our test runs used `aab3e1a`. Its panel and audio docs come from running the DJS firmware and from Pioneer's GPL driver sources. | GPL-2.0 |
| **bootmenu** | [freesp16/bootmenu](https://github.com/freesp16/bootmenu) v1.2.0 / v1.3.0: `src/unit.c`, `src/panel.c`, `docs/usage.md`, `docs/apps.md`, `CHANGELOG.md`. Its DJS support was run on a DJS-1000. | GPL-3.0 |
| **fs16-PR32** | [freesp16/freesp16 PR #32](https://github.com/freesp16/freesp16/pull/32), "Add DJS-1000 support" (closed, not merged; the work went on in DriftOS). It says the app was tested on a physical DJS-1000. | AGPL-3.0 (per the repository) |
| **DriftOS** | [hdslave/DriftOS](https://github.com/hdslave/DriftOS): `UPSTREAM.md`, `README.md`, `src/app/units/djs1000/`, `scripts/emu-smoke.sh`. It has an "experimental DJS-1000 profile" built on the freesp16 work. | AGPL-3.0 |
| **Pioneer** | The official DJS-1000 update (firmware 1.22), its change history, and the operating instructions; Pioneer DJ's [DJS-1000 announcement](https://www.pioneerdj.com/en/news/2017/djs-1000-standalone-dj-sampler/); Pioneer's GPL source release for the DJS-1000 (kernel config, codec drivers) | Vendor / GPL |
| **ours** | This repository: `src/plat/`, `src/panel.c`, `src/audio.c`, `boot/`. Our own test runs in the emulator (section 3.0). | AGPL-3.0 |

Facts about the update's files come from unpacking the official 1.22 update with the emulator's setup, read-only.
No firmware file is in this repository.

## 1. Hardware: SP-16 against DJS-1000

| | TORAIZ SP-16 | DJS-1000 | Status of the DJS fact |
|---|---|---|---|
| SoC | NXP i.MX6 Quad | NXP i.MX6 Quad | CONFIRMED: the same `imx` kernel build, and the boot menu's "same board" (bootmenu `unit.c`) |
| Kernel | Linux 3.0.101-2790-gc248ed7 | `3.0.101-2790-gc248ed7-svn3`, the same string | CONFIRMED: the 1.22 update's kernel image |
| Userland | glibc 2.13, armel soft-float, X (Xfbdev), ALSA, busybox | the same: Xfbdev/Xorg/Xvfb, `aplay`, `strace`, `evtest`, `fbset`, `ethtool`, `fw_printenv` | CONFIRMED: the 1.22 update's root file system |
| RAM | DDR3 (1 GB on the SP-16) | DDR3, size not published | ASSUMED the same (same board family). The capture kit reads `/proc/meminfo` |
| Storage | NAND (firmware, `/root/data`) + 8 GB eMMC (FAT, `/mnt/emmc`) | NAND + an internal FAT volume on `/mnt/emmc` for presets and user files | Mount points CONFIRMED (CC-emu); sizes ASSUMED (kit: `/proc/partitions`) |
| Screen | 7" colour LCD, 800 × 480, touch | 7" colour touch LCD, 800 × 480 | 7" CONFIRMED (Pioneer announcement). 800 × 480 CONFIRMED by the firmware: the touch calibration maps onto an 800 × 480 screen, the boot menu says "same screen", and the emulator's framebuffer is 800 × 480 RGB565. The LCD timing is ASSUMED to be the SP-16's (kit: `fbset`, `FBIOGET_VSCREENINFO`) |
| Touch | read by the panel MCU, raw X/Y big-endian at RX 0x2c / 0x2e | raw X/Y **little-endian at RX 0x5e / 0x60**; valid x 87–940, y 72–866; mapped with `/root/data/TouchPanelCalibration.xml` to 764 × 449 at (18, 7) | CONFIRMED in the emulator (CC-emu `panel-protocol.md`). Not checked on a unit: the boot menu logs raw touches "until it is checked on a unit" |
| GPU | Vivante GC2000 (`galcore`), GL ES 2 on fb | the same libraries (`libGLESv2-fb/-dfb/-wl`) | Libraries CONFIRMED (1.22 update). GL into an **X11 window stays black on the DJS**; GL straight to the framebuffer works (bootmenu changelog 1.2.0; DriftOS) |
| Panel MCU link | `/dev/subucom_spi0.1`, 128-byte frames, CRC-16/X-25, 3 ms | the same node, frame size, header bytes and CRC; **2 ms** exchange; **16-bit words little-endian**; other field offsets | CONFIRMED: CC-emu `panel-protocol.md` (from the GPL driver + the firmware), bootmenu `panel.c` (run on a unit) |
| Pads | 16 RGB, FSR, pressure | 16 RGB: two 16-bit readings per pad (RX 0x16 + 2n force, 0x36 + 2n contact); `/root/data/PadCalibration.xml` | CONFIRMED in the emulator (CC-emu). The SP-16 uses another file (`padcalibration.xml`) and other offsets |
| Knobs | 6 encoders under the screen, SELECT encoder; MASTER VOLUME + analog filter pots | 6 encoders (RX 0x08–0x12), SELECT (0x14); pots: FX LEVEL/DEPTH (0x5a), headphones LEVEL (0x5c) | CONFIRMED (CC-emu) |
| Touch strip | `/dev/cdc_spi2.0`, 4-byte frames, 8 LEDs | the same node and frame ("ribbon"), 8 LEDs | CONFIRMED (CC-emu) |
| DJ controls | none (TAP / NUDGE on screen) | TEMPO slider (two words: reference + wiper; ±6/10/16/WIDE), TEMPO RANGE, TEMPO RESET, NUDGE ±, SYNC, MASTER, FX ON/OFF, FX SELECT, PROJECT, SAMPLING, HOT SLICE | CONFIRMED (CC-emu; Pioneer operating instructions) |
| Missing on the DJS | | TRACK key, MASTER VOLUME pot, the analog filter and its pots | CONFIRMED (CC-emu's button map; the 1.22 app opens no filter DAC device) |
| Main audio out | AK4458 8-ch DAC: MAIN + OUT 3–8 (`hw:ak4458audio,0`, 16 × S16 slots) | **one stereo AK4452** for OUTPUT 1 (RCA) and OUTPUT 2/THRU (an analog copy, or INPUT thru): `hw:ak4452audio,1` | CONFIRMED: Pioneer's GPL kernel config and codec driver (two AK4452 links: 0 = headphones & input, 1 = master), CC-emu |
| Phones / input | AK4452 (`hw:ak4452audio,0`): PHONES out + LINE IN; 2nd AK4452 = filter send | AK4452 (`hw:ak4452audio,0`): PHONES out + INPUT | CONFIRMED (same sources) |
| Sample format | MAIN S16 (two slots per 32-bit sample); aux FLOAT/S32/S24/S16 | **S24_LE in 32-bit words, 2 ch, 64-frame periods × 2** on both links | CONFIRMED in the emulator: its stand-in accepts only S24_LE "as on the unit" (CC-emu `emulation.md`). DriftOS uses "stereo S24" on the DJS |
| Output mute | panel TX 0x66 hard mute | panel TX **0x6c bit 0** holds the outputs muted, bit 1 asks for standby, 0x6d = 4 | CONFIRMED (bootmenu `panel.c`, run on a unit; CC-emu) |
| USB-A host | stick, HID | stick, through the same `/proc/udev_usb1` / `/proc/udev_usbctn1` queues | CONFIRMED (CC-emu) |
| USB-B | audio / MIDI / mass storage gadget | USB MIDI device (`/proc/g_midi` in the 1.22 app). Whether more sits behind the port (a hub, a network adapter) is ASSUMED unknown | MIDI CONFIRMED (Pioneer operating instructions; 1.22 app strings); the rest: kit (`lsusb`) |
| Network | 1 Ethernet (LINK) | LINK port | CONFIRMED (Pioneer) |
| Pro DJ Link | follower (BPM/beat sync) | follower **and master** (Player mode since 1.20) | CONFIRMED (Pioneer's 1.20 change history) |
| DIN MIDI | IN, OUT/THRU (`snd-din-midi`, `midi_thru`) | the same modules | CONFIRMED (the 1.22 start script loads them) |
| Power | POWER key, standby via panel | POWER key at RX byte 5 bit 4; standby via TX 0x6c bit 1 | CONFIRMED (bootmenu, run on a unit) |

## 2. Software and boot

### 2.1 The stick route works on the DJS as it is

- **The same USB hook and key.** CONFIRMED in three ways:
  - The boot menu's one `autoexec.bin` runs on a real DJS-1000 (bootmenu, fs16-PR32).
  - The DJS update opens with the same key as the SP-16's.
  - `/root/pdj/decrypt_autoexec.sh` and the root file system's key file are byte-identical in the unpacked 1.22 DJS
    and 1.60 SP-16 updates. (We used a read-only comparison of the files from each update's layers.)
  - The stick's udev rule mounts it and runs the hook as root, which decrypts and runs `autoexec.sh` (CC-emu
    `emulation.md`).
- **One `autoexec.bin` serves both units.** CONFIRMED: the freesp16 boot menu (v1.2.0 and later) tells the unit apart
  by its installed official app (`EP113_Main_R` = DJS) and sets `BOOTMENU_UNIT=djs1000`. What is different on the DJS
  (bootmenu `docs/usage.md`):
  - it waits for the official app to start and then stops it;
  - it restarts the official app with the environment and signals it had at power-on;
  - it sends one all-lamps-off frame with the outputs **muted**, and leaves the 2 ms panel exchange **running**. The
    next program must clear the mute itself once its audio runs.
- **EMBER16 already runs this way.** In the DJS emulator, an unchanged EMBER16 SP-16 build was started from the boot
  menu v1.2.0. It drew the screen and read the panel and the strip (section 3.0).
- **EMBER16's own launcher (`boot/ember16boot.c`) is SP-16-only today.** It names `EP085_Main_R` and
  `BOOTMENU_UNIT=sp16`. For the DJS it needs:
  - unit detection, as bootmenu's `unit.c` does;
  - the DJS panel layout for its own input, mute and standby.

  Until then, DJS users start EMBER16 from the freesp16 boot menu. Its app-folder keys are the ones
  `boot/BOOT-CONTRACT.md` keeps.

### 2.2 Encryption and the update file

- The DJS update uses the same container, cipher and key handling as the SP-16. CONFIRMED: CC-emu's importer reads
  both (`docs/update-format.md`). Its layers are the same (`rootfs1-4`, `pdj`, `lib/bin/share.sfs`). Only the app
  differs: `/root/pdj/EP113_Main_R`.
- So a flashed update that replaces the app would also be possible. **This plan doesn't use one.** It can't be tested
  without a unit, a bad flash costs an owner their unit, and the stick route needs nothing flashed.

### 2.3 Which kernel

- **Stock 3.0.101 only.** EMBER16's Linux 6.12 backend (`SP16_PLAT=mainline`) is written for the SP-16's device tree:
  - the AK4458;
  - the analog filter DAC;
  - SP-16 panel frames.
- A DJS on 6.12 would need its own device tree (two AK4452s, no AK4458, the DJS's input and network parts, the 2 ms
  panel), its own audio checks, and hardware access to bring it up. That is out of scope here.
- The DJS build is `SP16_PLAT=stock` plus a DJS unit profile (section 5 and `docs/DJS_HANDOFF.md`).

## 3. EMBER16 layers to port

### 3.0 First result: EMBER16 unchanged in the DJS emulator (2026-12-19)

The emulator ran DJS firmware 1.22. On its virtual stick were the boot menu v1.2.0 `autoexec.bin` and `apps/ember16/`
(an unchanged EMBER16 SP-16 build). The log said:

- The boot menu found `unit=djs1000`, stopped `EP113_Main_R` and started EMBER16. The **screen reached the emulator**
  (800 × 480, through X and `src/emux.c`).
- **The panel and the strip opened and delivered frames:** `rx ~295 frames/s, 0 bad CRC`.
  - The SP-16 `plat_panel_open` turns the timer off, sets 3 ms and restarts it. It **reprogrammed the DJS link** from
    the boot menu's 2 ms to 3 ms.
  - The DJS backend must take over the running 2 ms link instead. The boot menu notes a pause may make the panel MCU
    mute.
  - The frames are decoded with the SP-16 map, so every control is wrong.
  - The TX lamp frames use the SP-16 layout.
  - **Don't run an unchanged SP-16 build on a real DJS**: it resets the panel link and sends SP-16-layout frames to the
    DJS's panel MCUs. That is harmless in the emulator, but untested on a unit.
- **`audio MISSING`**: `pcm open: No such device`. The app asks for `hw:ak4458audio,0`, which the DJS doesn't have.
- **`skin colour list missing`**: the DJS skin's files are named `PP_*.csv`; the SP-16's are `LS_*.csv`.
- It opened **TOUCH PANEL CALIBRATION** on its own. There was no SP-16 `touchcalibration.xml`, and touch was read at
  the SP-16 offsets. The calibration page itself drew correctly.

That is phase 1 minus the panel map. The binary, the libraries, X, the stick session and storage all work as they are.

### 3.1 Panel protocol: effort M (3–5 days), hardware check needed

**Transport** (`src/plat/plat_panel.h`) is a small change:
- Same node, ioctls, frame size and CRC.
- 2 ms instead of 3.
- Take over a running link as it is, as the boot menu does.
- Keep the exchange running on exit.
- Reader pacing at 2 ms.

**Field map** (`src/panel.c`) is the real work. It is a static SP-16 table today (big-endian words, SP-16 offsets) and
becomes a per-unit table. The DJS layout is CONFIRMED in the emulator (CC-emu `panel-protocol.md`) and partly on a unit
(bootmenu):

| Field | SP-16 | DJS-1000 |
|---|---|---|
| Word order | big-endian | little-endian |
| Buttons | bytes 1–5 | bytes 1–6 (byte 6: NUDGE ±, TEMPO RESET/RANGE, SYNC, MASTER, FX ON/OFF) |
| Encoders 1–6 / SELECT | 0x30–0x3a / 0x3c | 0x08–0x12 / 0x14 |
| Pads | SP-16 offsets | force 0x16 + 2n, contact 0x36 + 2n (contact > 59 = held) |
| Pots | MASTER VOL, filter CUTOFF | 0x5a FX LEVEL/DEPTH, 0x5c PHONES LEVEL |
| Tempo slider | — | 0x56 reference, 0x58 wiper |
| Touch | 0x2c / 0x2e BE | 0x5e / 0x60 LE |
| POWER | byte 5 bit 4 | byte 5 bit 4 |
| Single-colour lamps | on/dim bits in separate fields | 2-bit fields in TX 0x61–0x6b (0 off, 1 bright, 3 dim) |
| RGB lamps | 32 × RGB from TX byte 1 | the same: pads 0–15, steps 16–31 |
| Mute / standby | TX 0x66 / 0x67 | TX 0x6c bit 0 / bit 1, 0x6d = 4 |

- **Pads:** the DJS pad routine differs: a calibration threshold, a window, a curve and the contact word (CC-emu
  `panel-protocol.md`, "Pads"). It goes into `src/padsense.h` as a second profile.
- **Calibration files:** `/root/data/TouchPanelCalibration.xml` and `/root/data/PadCalibration.xml`. Both are
  read-only for us.
- **Touch strip:** the same frame; its 8 LEDs are lamp ids 0x0c–0x13.
- **Unknowns** (kit): the frame on a real unit, the touch mapping on a unit, RX byte 6 bit 0, a few unexplained lamp
  ids.

### 3.2 Audio routing and channel counts: effort M (4–6 days)

| | SP-16 (today) | DJS-1000 |
|---|---|---|
| MAIN | `hw:ak4458audio,0`, 16 × S16 slots, 64 × 2, blocking, clock master | `hw:ak4452audio,1`, 2 × S24_LE-in-32, 64 × 2, clock master |
| PHONES | `hw:ak4452audio,0` playback | the same; the PHONES LEVEL pot (0x5c) is read in the frame and applied digitally |
| LINE IN | `hw:ak4452audio,0` capture | the same (INPUT; its analog level knob is not seen by the app) |
| Analog filter loop | `hw:ak4452audio,1` | **none**. That name is MAIN on the DJS; the loop must never open |
| OUT 3–8 | 3 stereo pairs | none. OUTPUT 2 is an analog copy of MAIN or INPUT THRU, switched by the board |

**Work:**
- **Backend header:** `plat_audio_djs.h`.
- **A stereo S24 MAIN writer** beside the 16-slot one. It opens MAIN, then PHONES, and waits for MAIN before writing
  PHONES (DriftOS notes this matters).
- **The mute bit:** clear TX 0x6c bit 0 after the first MAIN period, and set it again before audio stops.
- **Routing:** OUT ASSIGN 3–8 folds into MAIN. Optionally the second pair goes to PHONES as a cue bus (DriftOS does
  this).
- **Hide the analog filter.**
- **The OUTPUT 2 source switch** is a board line. Don't touch it until a unit shows which line it is.

### 3.3 Display geometry: effort S (1 day)

- **The DJS screen is 800 × 480**, the same as the SP-16 (section 1). No layout work is needed.
- **Draw path:** the stock-kernel CPU path (JUCE's X11 window on Xfbdev) works in the emulator. On a unit it is
  ASSUMED to work, because the stock DJS app draws through X.
- **GPU path:** GPU GRAPHICS (`src/gpufb.c`, GL straight to fb) is ASSUMED to work, since the boot menu's GL-to-fb
  works on a DJS. Leave it **off by default on the DJS** until it has run on a unit.

### 3.4 Input mapping: effort M (3–4 days, plus decisions)

| DJS control | EMBER16 function (proposed) |
|---|---|
| MUTE, SLICE, SCALE | the same pad modes |
| **No TRACK key** | pressing the lit pad-mode key again returns to TRACK; SHIFT + MUTE = TRACK as a second route. ASSUMED that stock DJS behaves like the first |
| HOT SLICE | phase 3: a HOT SLICE pad mode (each pad plays from its slice to the end); unassigned until then |
| SHIFT, REC, STOP/GATE, PLAY, PATTERN, SCENE, steps 1–16, BAR 1–4, BACK, HOME/UTILITY, SELECT + push, 6 knobs | the same as the SP-16 |
| RIBBON HOLD, RIBBON MODE | the SP-16's HOLD, MODE |
| PROJECT | opens PROJECT |
| SAMPLING | opens SAMPLING / LIVE SAMPLING |
| FX SELECT | the selected track's FX page; with SHIFT, MASTER FX |
| FX ON/OFF + FX LEVEL/DEPTH | phase 2: bypass and mix of MASTER FX slot 1 (as DriftOS does); phase 3: a Performance FX bus |
| TEMPO slider, TEMPO RANGE, TEMPO RESET | a live tempo bend over the project BPM, not saved; RESET locks the fader out |
| NUDGE + / − | EMBER16's NUDGE (a held tempo bend) |
| SYNC | follow Pro DJ Link (or MIDI clock) for the session |
| MASTER (SYNC MASTER) | phase 2: send MIDI clock; phase 3: **Pro DJ Link master** (new work) |
| PHONES LEVEL pot | the headphone level, digital |
| — (no MASTER VOLUME pot) | the MAIN level in UTILITY |
| — (no analog filter pots) | the filter feature is hidden |
| POWER, USB STOP | as on the SP-16, with the DJS bits |

### 3.5 Assets: required before phase 1 can be shown to anyone

**Why the DJS can't use stock pictures.** We compared the two firmware skins:
- The DJS skin has **1,749 pictures**; the SP-16's has 1,907.
- **1,334 file names are shared, but only 47 files are byte-identical**; 573 SP-16 pictures don't exist on the DJS.
  This compares bytes, not pixels, but the conclusion holds either way.
- The DJS's layout and colour CSVs are named `PP_*`, not `LS_*`.
- The font file is the same, but it is Pioneer's.

**So EMBER16's own assets (OWN mode) must be complete and must run without `/root/gui`.** The DJS needs:
1. **Coverage:** every picture on every page drawn in OWN mode, with **zero reads of `/root/gui`**.
2. **An open-licence font** shipped with EMBER16.
3. **Our own colour and layout tables**, so `skin_init` (`LS_ColorList.csv`) and the `LS_L_*.csv` layouts aren't
   needed.
4. **DJS-only pictures:**
   - a tempo readout with the RANGE badge and the fader-locked state;
   - SYNC / MASTER status;
   - a HOT SLICE icon;
   - the performance-FX state;
   - a PHONES level overlay;
   - the OUTPUT 2 source.
5. **Our own splash.** No Pioneer marks. The unit name may appear in text only.
6. **Lamp colours** stay theme tokens in code.
7. **Nothing that assumes the TRACK key, the analog filter or 8 outputs**, unless it hides cleanly.

### 3.6 Skin CSV and layout dependence: effort S once OWN assets exist

- Colours and layouts come from `/root/gui/Resource/skin16` today (`src/skin.c`, `juce/app/Main.cpp`).
- On the DJS those files are absent.
- So the DJS profile takes colours and positions from EMBER16's own tables only, and never copies the unit's skin.

### 3.7 Project files: effort S to check, M if a writer is needed

- ASSUMED shared: `.prj` / `.scn` / `.tpkg` and the `PIONEER DJ SAMPLER/` tree. DJS 1.10 adopted the SP-16's folder
  names (Pioneer's change history).
- The DJS has no FX2, MASTER/SEND FX, 8 outputs or analog filter in its UI. It adds Performance FX and HOT SLICE.
- EMBER16 writes stock `.prj` plus its `.prj.sp16x` sidecar on both units.

Checks, all in the emulator:
1. An EMBER16 project opens in the stock DJS app.
2. A factory DJS project opens in EMBER16.
3. An SP-16 project opens on the DJS.

If the DJS app refuses something, the DJS profile writes a DJS-safe subset and keeps the rest in the sidecar.

### Effort summary (one developer with the emulator; unit time on top)

| Layer | Effort |
|---|---|
| Unit detection + profile plumbing | S (1–2 d) |
| Panel transport + DJS field map + lamps + touch + pads | M (3–5 d) |
| Audio backend | M (4–6 d) |
| Display | S (1 d) |
| Input mapping + DJ controls | M (3–4 d) |
| Assets | **blocker**: OWN assets complete (DJS extras S–M after that) |
| Skin CSV independence | S (1 d) |
| Project compatibility | S check / M writer |
| EMBER16's launcher on the DJS | S–M (2–3 d) |
| HOT SLICE, Performance FX bus, Pro DJ Link master | L (2–3 weeks, phase 3) |

## 4. Risks, unknowns, and what a DJS owner can give us

### Top risks

1. **No unit.** Panel and audio facts are confirmed in the emulator only. Mitigation: the capture kit, then short
   hardware sessions.
2. **The output mute and pops.** The panel holds the outputs muted until the app clears TX 0x6c bit 0. Mitigation:
   clear it after audio runs, set it before audio stops, and keep the logic in one place.
3. **GPIO lines.** On the SP-16 some GPIO reads switch the unit off. The DJS's lines are unknown. Rule: **no
   `/dev/gpiodrv` access in the DJS profile** until a unit shows them.
4. **Assets:** phase 1 can't be shown until OWN mode covers every page.
5. **Pad feel:** the DJS has another pad routine and calibration.
6. **The GPU path** on the DJS is unproven; it stays off by default.
7. **Licence credit** for any reused freesp16 / DriftOS code (section "Credits").
8. **Two units, one codebase:** a DJS change must never alter the SP-16 build (build flag + profile, see the handoff).

### Minimum hardware access needed

All read-only, all in the capture kit (`tools/djs_capture/`):

| Need | Why | Where in the kit |
|---|---|---|
| Firmware version, app size and MD5 | match our map to their release | boot menu header, `system.txt` |
| `/proc/cpuinfo`, `meminfo`, `partitions`, `mounts`, `dmesg`, `lsmod`, `/proc/devices`, `/proc/iomem` | SoC, RAM, storage, drivers | `system.txt`, `dmesg.txt` |
| Panel RX frames while every control is moved in a known order | the field map on hardware, incl. touch and pads | `panel_rx.bin` + the checklist |
| The panel driver's running settings | the 2 ms take-over | `capture.log` |
| The framebuffer mode, the X server's arguments | display backend | `display.txt` |
| ALSA cards and PCMs, optionally each PCM's formats | audio backend | `audio.txt` |
| USB tree, network interfaces (masked), MIDI ports, input devices | USB-B, HID | `usb.txt`, `network.txt`, `midi.txt`, `input.txt` |
| Touch and pad calibration values | touch mapping, pad thresholds | `calibration.txt` |
| Boot environment without addresses or serials | the boot chain | `bootenv.txt` |
| The boot menu's log | raw touches, unit detection, panel take-over | `bootmenu.log` |

Later, for phase 2, we need a session rather than the kit:
- the stock app's TX frames while it runs;
- recordings of OUTPUT 1 and PHONES;
- pad hits with a known force.

### The capture kit

`tools/djs_capture/`, tested in the DJS emulator (see its README).
- **`djscap`** (armel, glibc 2.13) is the boot-menu entry. It runs `djs_capture.sh` and can do two reads:
  - `--fbinfo` prints the framebuffer settings (read-only ioctls).
  - `--panel` records RX frames (poll + read; it logs the driver settings).
  - `--setup` is opt-in: it starts a silent link exactly as the boot menu does (RAM state only).
- **`djs_capture.sh`** records the panel for 150 s while the owner follows a checklist, then collects the facts above.
  - It masks MACs, IPs and serials, and puts a 15 s limit on every command.
  - It never reads the stick's `/proc` message queues, `/dev/gpiodrv`, `/dev/watchdog`, `/sys/class/backlight` or
    codec registers, and it copies no Pioneer file.
  - The result is a `.tar.gz` on the stick.
- **The route:** the freesp16 boot menu's released `autoexec.bin` plus `apps/djscap/`. No key and no shell are needed.

## 5. Phased plan

| Phase | Goal | Work | Effort | Needs a unit? |
|---|---|---|---|---|
| **0** | Research + captures | This plan, the capture kit, a DJS owner runs it, decode `panel_rx.bin`, project round-trips in the emulator, decide the DJS-only controls | 2–3 days + 1 hour of an owner's | the kit only |
| **1** | Boots and draws on the DJS | `SP16_UNIT=djs1000` build + profile; panel take-over at 2 ms; DJS field map for BACK / HOME / SELECT / knobs / touch; audio off; OWN assets only, no skin reads. In the emulator, then once on a unit | 4–6 days + **OWN assets complete** | a short session |
| **2** | Audio + full panel | Stereo S24 MAIN + PHONES + LINE IN, mute bit, routing fold; every button, pad, lamp, strip LED; tempo fader, NUDGE, SYNC, MASTER (MIDI clock), FX ON / LEVEL, PROJECT, SAMPLING; EMBER16's launcher learns the DJS | 2–3 weeks | yes: 2–3 sessions |
| **3** | Full EMBER16 on the DJS | Every page on the DJS profile, SP-16-only features hidden; HOT SLICE; Performance FX bus; Pro DJ Link master; projects both ways; package and docs; GPU opt-in | 3–5 weeks | yes, or the DJS owners own this phase |

Phase 1's code can start now in the emulator. Its visible result needs OWN assets. Phase 2 needs a unit.

## Credits

- **Commit Collective**, for the DJS-1000 emulator (GPL-2.0). Its panel protocol, audio and update-format docs are the
  main source for sections 1 and 3, and our tests ran in it.
- **The freesp16 project**, for the boot menu (GPL-3.0) and the first DJS-1000 app port (PR #32): unit detection, the
  DJS panel take-over and mute logic, and the DJ control mapping.
- **DriftOS** (AGPL-3.0), for its DJS profile notes: the stereo S24 codec group, PHONES as the second pair, and the
  tempo fader and SYNC behaviour.

No code from these projects is in this document. Any code reused later keeps its notice and is listed in
`THIRD_PARTY.md`.
