# DJS-1000 capture kit

A read-only kit for a DJS-1000 owner. It collects what the EMBER16 DJS port needs from a real unit (see
`docs/DJS_PORT_PLAN.md`, section 4). About 10 minutes of your time.

**It changes nothing on the unit.** Nothing is installed or flashed. It doesn't change a setting or write to the unit's
internal memory. It runs from a USB stick; pull the stick and the unit is exactly as before. It doesn't copy any
Pioneer file. MAC addresses, IP addresses and serial numbers are masked before anything is saved.

## How it runs (and how to get a shell)

The DJS-1000 runs `autoexec.bin` from a USB stick as root through its own USB hook. The SP-16 has the same hook,
and the hook script and key file are byte-identical in the two firmware updates. The community boot menu
(github.com/freesp16/bootmenu, v1.2.0 or newer) uses that hook on both units, and it has been run on a DJS-1000.
This kit is an app for that boot menu. So **no shell is needed**, and you need no key: the boot menu's released
`autoexec.bin` is already encrypted for the units.

If you already have a root shell on the unit (a boot-menu development image with SSH, or your own `autoexec.bin`), you
can skip the menu: copy `apps/djscap/` anywhere on the stick and run `sh djs_capture.sh /media/usb1/sda1`.

## You need

- A FAT32 USB stick with about 50 MB free.
- `autoexec.bin` from the boot menu's latest release: https://github.com/freesp16/bootmenu/releases/latest
- This kit: the contents of `kit/` after `tools/djs_capture/build.sh` (or the zip we send you):
  `apps/djscap/` (djscap, djs_capture.sh, app.ini), `bootmenu.conf`, `djs_capture.conf`.

## Steps

1. Copy `autoexec.bin` and the kit's contents to the **root** of the stick. If the stick already has a
   `bootmenu.conf`, add the line `timeout=0` to it instead of replacing it. Then the menu waits for you and does not
   start the kit a second time on its own.
2. Switch the DJS-1000 on and wait for its normal HOME screen. **Then** plug the stick in.
3. The boot menu appears. Write down the firmware version shown in its header.
4. Turn SELECT to **DJS CAPTURE (read-only)** and push SELECT.
5. The screen goes dark or stays still, which is normal. **Start the checklist below straight away.** You have
   150 seconds. Do the steps slowly, in this order, and leave about 2 seconds between steps:
   1. Press and release every button once: left to right, top to bottom. Include SHIFT, the 4 pad-mode keys, all
      16 step keys, the 4 bar keys, NUDGE + and −, TEMPO RANGE, TEMPO RESET, SYNC, MASTER, FX ON/OFF, FX SELECT,
      PROJECT, SAMPLING, BACK, HOME. **Not** POWER, and not USB STOP.
   2. Turn each of the 6 knobs under the screen 5 clicks right, then 5 clicks left. Then do the same with SELECT, and
      push SELECT once.
   3. Move the TEMPO slider from end to end, then back to the centre.
   4. Turn FX LEVEL/DEPTH from minimum to maximum, then back. Then do the same with the headphones LEVEL knob.
   5. Tap pads 1 to 16 once each, softly. Then press pad 1 hard and hold it for 2 seconds.
   6. Touch the screen in the four corners (top left, top right, bottom left, bottom right), then the centre.
   7. Slide a finger on the touch strip from bottom to top.
6. Wait. When the boot menu comes back (about 3 minutes after you started), the capture is done.
7. Push BACK twice to go back to the official software, or switch off. Then pull the stick.

## Send back

- `djs_capture-<date>-<time>.tar.gz` from the root of the stick.
- `bootmenu.log` from the root of the stick. (A copy is also inside the archive.)
- The firmware version from step 3.
- One line on anything you did differently from the checklist (a skipped button, a different order).

Please look inside the archive before you send it. It holds only text files and `panel_rx.bin`, the raw frames of
your button presses. Remove anything you would rather not share.

## Options (`djs_capture.conf` on the stick)

| key | default | what it does |
|---|---|---|
| `panel_seconds` | 150 | how long the panel is recorded |
| `panel_setup` | 0 | 1: if the panel sends nothing in the first 2 s, start its exchange the way the boot menu does on a DJS-1000. This changes the driver's running state, in RAM only, until the next power-on. Use it only if a first run's `capture.log` says `0 frames`. |
| `audio` | 0 | 1: also open each sound device for 1 s of silence to list the formats it takes. The outputs stay muted by the panel while the kit runs. |

## What it reads

`/proc` (CPU, memory, partitions, mounts, interrupts, devices, `dmesg`), the ALSA card and PCM lists, `lsusb`, `ifconfig`
/ `ip` / `ethtool` (masked), `aconnect -l`, `/proc/bus/input/devices`, the framebuffer's settings (the read-only
`FBIOGET_*` ioctls and `/sys/class/graphics/fb*`), `fw_printenv` without address or serial lines, the pad and touch
calibration files in `/root/data`, and the size and MD5 of the official application (not the file itself).

It never touches the following. On the SP-16, several of them crash the unit or switch it off:
`/dev/gpiodrv`, `/dev/watchdog`, `/sys/class/backlight`, codec register files, `/dev/mtd*` writes, `/dev/subucom_spi0.0`
(the panel's updater).

## For us: reading the results

`panel_rx.bin` is a series of records: an 8-byte little-endian time in microseconds, then one 128-byte RX frame.
Decode it against the DJS field map in `docs/DJS_PORT_PLAN.md` (section 3.1): byte 1 to 6 buttons, LE16 encoders at
0x08 to 0x14, pads at 0x16 and 0x36, slider at 0x56 and 0x58, pots at 0x5a and 0x5c, and touch at 0x5e and 0x60.

## Tested

In the DJS-1000 emulator (commit-collective/djs1000-emulator at `aab3e1a`, firmware 1.22), started from the boot menu
v1.2.0, 2026-12-19:
- it runs from RAM (`run_from=ram`), writes every text file, packs the archive, and the menu comes back;
- `audio=1` lists each stream's setup (S24_LE, 2 channels in the emulator's stand-in);
- masking works (`ifconfig` shows `XX:XX:...` and `x.x.x.x`);
- with `panel_setup=1`: `5011 frames (0 bad header/CRC)` in 15 s, and the driver settings were logged before
  (`timer=0`) and after (`timer=1 interval=2 bits=32`).

What the emulator can't show is the read-only default. Its stand-in gives each process its own link with the timer
off, so a read-only reader gets 0 frames there. On a unit, Pioneer's driver keeps one exchange per device, and the boot
menu leaves it running, so the read-only default is expected to record. **Not run on a real DJS-1000 yet.** If
`capture.log` says `0 frames`, run it again with `panel_setup=1`.
