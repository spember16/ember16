# EMBER16 on the DJS-1000: first test

Status 2026-12-20. This is the first EMBER16 build for a real DJS-1000. It is a **smoke test**: does EMBER16 start,
draw and read the panel on your unit? It is not a usable DJS version yet. Read `docs/DJS_PORT_PLAN.md` for the full
plan.

Nothing in this test installs or flashes anything. Everything runs from a USB stick. Pull the stick, and the boot menu
starts the official software again; the unit is exactly as before.

## The order

1. **The capture kit** (read-only). Run it first and send us the results. It tells us what your unit really has.
2. **The EMBER16 DJS test build** on the stock system. It can follow in the same session.
3. **The experimental Linux 6.12 kernel.** Not runnable yet. It waits for what step 1 shows (see below).

## You need

- A FAT32 USB stick with about 50 MB free. Not one that holds anything you need.
- `autoexec.bin` from the freesp16 boot menu's latest release (v1.3.0 or newer):
  https://github.com/freesp16/bootmenu/releases/latest
- The test kit: the folder `build/djs_test/stick/` made by `tools/djs_test/make_djs_test.sh`, or the zip we send you.
  Check it against its `SHA256SUMS`.
- **Unplug MIDI gear and the LINK cable** for this test. This build sends no MIDI, but it still listens on the MIDI ports
  and the network as on the SP-16; that has not been checked on a DJS-1000.

## Set up the stick

Copy `autoexec.bin` and everything in the kit to the **root** of the stick:

```
autoexec.bin            (the boot menu, from its release page)
bootmenu.conf           timeout=0: the menu waits for your choice
apps/djscap/            step 1, the capture kit
djs_capture.conf
apps/ember16djs/        step 2, EMBER16 DJS TEST
djs_test.conf           minutes=10: EMBER16 quits by itself after this time
DJS_TEST.md             this file
CAPTURE_README.md       the capture kit's steps and button checklist
SHA256SUMS
```

## Step 1: the capture kit

Follow `CAPTURE_README.md` on the stick (`tools/djs_capture/README.md` in the source). In short: switch the unit on, wait for its HOME
screen, plug the stick in, choose **DJS CAPTURE (read-only)** in the boot menu, then work through the button checklist
in the order given. The menu comes back after about 3 minutes.

**Send us the results before you go on to step 3.** Step 2 can follow straight away.

## Step 2: EMBER16 DJS TEST (stock kernel)

In the boot menu, choose **EMBER16 DJS TEST**.

What this build does, and does not do:
- **The panel is read only.** It reads the frames the boot menu's panel link delivers. It sends nothing to the panel
  and changes no driver setting. So **the pad and button lamps stay off**, and the outputs **stay muted**: there is
  **no sound** in this build.
- No sound device is opened. No MIDI is sent, and the DIN THRU switch is left as the unit set it. The touch strip is not
  opened. No GPU, no backlight change, no board line, no system command.
- The unit's internal storage (`/mnt/emmc`, and `/root/data` if it is the unit's own) is **read-only for EMBER16**.
  Its settings and log go to the stick (`ember16djs-data/`).
- It runs only when the boot menu says the unit is a DJS-1000. On anything else it stops at once.
- It **quits by itself after 10 minutes** (change `minutes=` in `djs_test.conf`, 1 to 60) and the boot menu comes back.
  SHIFT + BACK held for 2 seconds also quits, if the key map below is right.

What to expect:
- The screen should draw. **Many pictures will be missing or wrong**: EMBER16 still uses the SP-16's screen files,
  and the DJS-1000's are different. That is expected.
- **TOUCH PANEL CALIBRATION** may open first. Please do it: it tests the touch screen. The result is saved on the stick
  only.
- Then, slowly, with about 2 seconds between steps:
  1. Press each button once, left to right, top to bottom (not POWER, not USB STOP).
  2. Turn each of the 6 knobs under the screen 5 clicks right, 5 left. Then SELECT, and push it.
  3. Tap the 16 pads once each. Move the TEMPO slider end to end, then FX LEVEL/DEPTH and the headphones LEVEL.
  4. Touch the screen in the four corners and the centre.
  5. Try BACK, HOME, the 6 knobs and SELECT on the screen, and write down what happens.
- Every control you move is written to the log as a `[djs]` line (for example `[djs] key back down`,
  `[djs] knob3 +5`, `[djs] pad 4 down force ...`, `[djs] touch down raw x ... y ...`), whether or not EMBER16 acts
  on it.
- Wait until it quits by itself, or hold SHIFT + BACK. Then push BACK twice in the menu to go back to the official
  software, or pull the stick.
- **POWER does nothing while EMBER16 DJS TEST runs** (standby needs a panel frame this build does not send). To stop
  early, **pull the stick**: the boot menu ends EMBER16 and starts the official software.

**If nothing reacts:** that is a possible result, and a useful one. Wait for the time limit; the menu comes back. If
the screen stays frozen even after you pull the stick, unplug the power cable, wait 10 seconds and plug it back in.

## Step 3: the experimental Linux 6.12 kernel (not runnable yet)

EMBER16 on the SP-16 can also run on Linux 6.12 (the newkernel project, started from the stock system with kexec: no
flash write). **That path refuses the DJS-1000 on purpose**, and this test does not change that. Its SP-16 device tree
drives SP-16 pins and power lines; on a DJS-1000 those could be anything.

What exists today is a **trimmed DJS-1000 kernel skeleton** (a draft for the newkernel project): the SoC only, no board devices, and deliberately no memory node, so it is not expected
to boot. It is there for review. To fill it in we need, from your step 1 results:

| We need | From the capture kit |
|---|---|
| RAM size and layout | `system.txt`: `/proc/meminfo`, `/proc/iomem` |
| Display mode and timing | `display.txt`: `fbset`, the framebuffer settings |
| Sound cards, links and formats | `audio.txt` |
| Network PHY, PMIC, eMMC controller | `dmesg.txt`, `system.txt` (`/proc/partitions`) |
| USB-B part | `usb.txt` |
| The panel link as the boot menu leaves it | `capture.log` |

and a read of Pioneer's DJS-1000 GPL board file. Only then will there be a 6.12 test build, with its own opt-in and its
own instructions. **Please don't try to start 6.12 on the DJS-1000 before that.**

## Rolling back

Nothing to roll back: nothing is installed. Pull the stick and the boot menu starts the official software again; or
switch the unit off and on. To clean the stick, delete `apps/ember16djs/` and `ember16djs-data/`.

## Send back

- Step 1: `djs_capture-<date>-<time>.tar.gz` and the firmware version (see the capture kit's README).
- Step 2:
  - `bootmenu.log` from the stick's root;
  - `ember16djs-data/sp16app.log`;
  - a phone photo of the screen, if you can;
  - one line per checklist step on what you saw (for example "BACK did nothing", "knob 1 moved the list").
- Anything that surprised you: a sound, a lamp, a hang, a restart.

Please look through the logs before you send them. They hold no addresses or serial numbers that we know of, but remove
anything you would rather not share.

## Known unknowns

- **The panel frames.** The DJS-1000 key map in this build comes from the DJS-1000 emulator, not from a unit. If the
  boot menu's panel link does not deliver frames to a read-only reader on your unit, EMBER16 sees no input (the
  capture kit's `capture.log` tells us the same).
- **Touch:** raw touch values are read at the DJS offsets; how they map to the screen is not checked on a unit.
- **No TRACK key on the DJS-1000.** Not mapped in this build.
- **POWER** is not mapped (standby needs a panel frame this build does not send). Switch off after EMBER16 has quit,
  or pull the stick first.
- **Pads, the strip, the TEMPO slider and the DJ keys** are logged only.
- **Screen pictures** come from the unit's own skin, which is not the SP-16's. Wrong or missing pictures are expected.

## Building it yourself

```
docker build -t sp16-app-tc:native -f toolchain/Dockerfile.native toolchain   # once
SP16_UNIT=djs1000 sh juce/build_app.sh     # -> build/ember16-djs1000 (stock kernel only)
sh tools/djs_test/make_djs_test.sh         # -> build/djs_test/stick/ (app + capture kit + SHA256SUMS)
```

`SP16_UNIT=djs1000` adds `-DSP16_UNIT_DJS1000=1`. The SP-16 build (`SP16_UNIT=sp16`, the default) is unchanged: its
objects are identical to the build without this switch, apart from the build time on the ABOUT page. The DJS code is in
`#ifdef SP16_UNIT_DJS1000` blocks in `src/panel.c`, `src/audio.c`, `juce/app/Main.cpp`, `juce/app/System.h`,
`juce/app/mix/Dsf.h`, `juce/app/PreTestCore.h`, and in `juce/app/units/djs1000/DjsTest.h`.

What has been checked, and how:
- **In the DJS-1000 emulator** (commit-collective/djs1000-emulator `aab3e1a`, firmware 1.22, boot menu v1.3.0), with a
  full system-call trace (QEMU strace): it starts from the menu as `BOOTMENU_UNIT=djs1000`; the only device it opens
  is the panel, read-only; it opens no sound device; it writes only to the stick; it quits back to the menu at its time
  limit. The emulator has no internal storage mounted and gives a read-only reader no panel frames, so it cannot show
  the two points below.
- **The start-up guard** (`DjsTest.h`), built natively and run as root in a container with a RAM disk on `/mnt/emmc`:
  it refuses `BOOTMENU_UNIT=sp16`; with `djs1000`, writes to `/mnt/emmc` fail with "Read-only file system" inside
  EMBER16 and still work outside it. That container runs a current Linux kernel, not the DJS-1000's 3.0.
- **The DJS frame decoder** (`src/panel.c`), on a computer with made-up frames in the DJS layout: keys, a DJS-only key,
  knobs, SELECT, a pad, touch and the TEMPO slider come out as expected. Real frames from a unit have not been seen.
