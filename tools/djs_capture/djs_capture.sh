#!/bin/sh
# DJS-1000 capture kit: what EMBER16's DJS port needs to know about a real unit. READ-ONLY.
#
# Started by djscap (the boot-menu entry), or by hand from any root shell on the unit:
#     sh djs_capture.sh [OUTPUT_PARENT_FOLDER]          (default: the stick, $BOOTMENU_STICK or /media/usb1/sda1)
#
# What it does, in order:
#   1. PANEL (150 s): records the raw panel frames while you work through the control checklist in README.md.
#      The panel is only read (no lamp frame, no setting). If djscap is missing, this step is skipped.
#   2. INFO: copies text from /proc, ALSA, USB, network, the framebuffer settings and the two calibration files.
#   3. Packs everything into djs_capture-<time>.tar.gz on the stick, syncs, and exits (the boot menu comes back).
#
# Every command has a 15 s limit, so one stuck read cannot stop the kit before it packs.
# What it never does: read the stick's message queues in /proc (/proc/udev_usb*: a read consumes them), write to the
# unit's internal memory (NAND, eMMC, /root/data), change a setting, open a sound
# device (unless you put "audio=1" in djs_capture.conf, see README.md), read /dev/gpiodrv, /dev/watchdog,
# /sys/class/backlight or any codec register file (on the SP-16 several of these crash or power off the unit), or copy
# any Pioneer file (the application, its pictures, its scripts). MAC addresses, IP addresses and serial numbers are
# masked before anything is written.
#
# SPDX-License-Identifier: AGPL-3.0-only

HERE=$(cd "$(dirname "$0")" 2>/dev/null && pwd)
STICK=${1:-${BOOTMENU_STICK:-/media/usb1/sda1}}
STAMP=$(date +%Y%m%d-%H%M%S 2>/dev/null || echo now)
OUT="$STICK/djs_capture-$STAMP"
CONF="$STICK/djs_capture.conf"
PANEL_SECONDS=150
AUDIO=0
PANEL_SETUP=0
[ -f "$CONF" ] && {
    v=$(sed -n 's/^panel_setup=\([01]\).*/\1/p' "$CONF"); [ -n "$v" ] && PANEL_SETUP=$v
    v=$(sed -n 's/^panel_seconds=\([0-9]*\).*/\1/p' "$CONF"); [ -n "$v" ] && PANEL_SECONDS=$v
    v=$(sed -n 's/^audio=\([01]\).*/\1/p' "$CONF"); [ -n "$v" ] && AUDIO=$v
}
mkdir -p "$OUT" || { echo "djs_capture: cannot write to $STICK"; exit 1; }
LOG="$OUT/capture.log"

# masks MAC addresses, IPv4 addresses and serial / UID lines
mask() {
    sed -e 's/[0-9A-Fa-f][0-9A-Fa-f]\(:[0-9A-Fa-f][0-9A-Fa-f]\)\{5\}/XX:XX:XX:XX:XX:XX/g' \
        -e 's/\([^0-9.]\|^\)[0-9]\{1,3\}\.[0-9]\{1,3\}\.[0-9]\{1,3\}\.[0-9]\{1,3\}\([^0-9.]\|$\)/\1x.x.x.x\2/g' \
        -e 's/^\(Serial[[:space:]]*:\).*/\1 (masked)/' \
        -e '/[Ee][Tt][Hh][Aa][Dd][Dd][Rr]\|[Ss][Ee][Rr][Ii][Aa][Ll]\|[Mm][Aa][Cc][Aa][Dd][Dd][Rr]\|uid=/ s/=.*/=(masked)/'
}
# run a command with a 15 s limit (busybox has no timeout), label it, mask it, append to a file
run() {
    f=$1; shift
    echo "### $*" >> "$OUT/$f"
    "$@" > "$OUT/.run" 2>&1 &
    p=$!
    ( sleep 15; kill "$p" 2>/dev/null && echo "(stopped after 15 s)" >> "$OUT/.run" ) &
    w=$!
    wait "$p" 2>/dev/null
    kill "$w" 2>/dev/null
    mask < "$OUT/.run" >> "$OUT/$f"; echo >> "$OUT/$f"
    rm -f "$OUT/.run"
}
# print a file if it exists and is readable, masked
show() { f=$1; shift; for p in "$@"; do [ -r "$p" ] && run "$f" cat "$p"; done; }

echo "djs_capture: start $STAMP, out $OUT, panel ${PANEL_SECONDS}s, panel_setup=$PANEL_SETUP, audio=$AUDIO" | tee -a "$LOG"
env | grep '^BOOTMENU_' | mask > "$OUT/env.txt"

DJSCAP=${DJSCAP:-$HERE/djscap}                     # set by djscap: its own copy (in RAM when the stick is FAT)

# 1. the panel, first, so the checklist can start right away
if [ -x "$DJSCAP" ]; then
    echo "panel: recording ${PANEL_SECONDS}s - do the checklist now" >> "$LOG"
    if [ "$PANEL_SETUP" = 1 ]; then
        "$DJSCAP" --panel "$OUT/panel_rx.bin" "$PANEL_SECONDS" --setup >> "$LOG" 2>&1
    else
        "$DJSCAP" --panel "$OUT/panel_rx.bin" "$PANEL_SECONDS" >> "$LOG" 2>&1
    fi
    sync
else
    echo "panel: djscap not found beside the script, skipped" >> "$LOG"
fi

# 2. information (all reads)
run system.txt uname -a
show system.txt /proc/version /proc/cmdline /proc/cpuinfo /proc/meminfo /proc/devices /proc/misc /proc/partitions \
    /proc/mtd /proc/mounts /proc/filesystems /proc/interrupts /proc/iomem /proc/swaps /tmp/release.txt \
    /root/pdj/app.rev /tmp/subucom1.rev /tmp/subucom2.rev
run system.txt df
run system.txt free
run system.txt ps
run system.txt lsmod
for a in /root/pdj/EP113_Main_R /root/pdj/EP085_Main_R; do
    [ -f "$a" ] && run system.txt sh -c "ls -l '$a'; md5sum '$a'"
done
run dmesg.txt dmesg
show dmesg.txt /var/log/messages

run devices.txt ls -l /dev /dev/snd /dev/input
run devices.txt ls /sys/class /sys/class/graphics /sys/class/sound /sys/class/spi_master /sys/class/i2c-dev /sys/class/input
run devices.txt ls /sys/bus/spi/devices /sys/bus/i2c/devices /sys/bus/platform/devices

"$DJSCAP" --fbinfo > "$OUT/display.txt" 2>&1
run display.txt fbset -s
for g in /sys/class/graphics/fb0 /sys/class/graphics/fb1; do
    show display.txt "$g/name" "$g/modes" "$g/mode" "$g/virtual_size" "$g/bits_per_pixel" "$g/stride" "$g/blank"
done
run display.txt sh -c "ps | grep -i '[X]fbdev\|[X]org\|[X]vfb'"
show display.txt /sys/module/galcore/parameters/contiguousSize /sys/module/galcore/parameters/contiguousBase

show audio.txt /proc/asound/version /proc/asound/cards /proc/asound/devices /proc/asound/pcm /proc/asound/timers \
    /proc/asound/seq/clients /etc/asound.conf
for c in /proc/asound/card*; do show audio.txt "$c/id"; done
run audio.txt aplay -l
run audio.txt aplay -L
run audio.txt arecord -l
if [ "$AUDIO" = 1 ]; then
    # opens each stream for one second of silence to list what it accepts (the panel keeps the outputs muted)
    for d in hw:ak4452audio,0 hw:ak4452audio,1 hw:ak4458audio,0; do
        run audio.txt aplay -q -D "$d" -v -d 1 -t raw -f S24_LE -c 2 -r 44100 /dev/zero
        run audio.txt arecord -q -D "$d" -v -d 1 -t raw -f S24_LE -c 2 -r 44100 /dev/null
    done
fi

run usb.txt lsusb
run usb.txt lsusb -t
run usb.txt ls /sys/bus/usb/devices
# not read: /proc/udev_usb1 and /proc/udev_usbctn1 are message queues (a read takes the stick's announcement away),
# and /proc/g_midi is a driver control file: listed only
run usb.txt ls -l /proc/g_midi /proc/udev_usb1 /proc/udev_usbctn1

run network.txt ifconfig -a
run network.txt ip addr
run network.txt ip route
run network.txt ethtool eth0

run midi.txt aconnect -l
run midi.txt amidi -l
show input.txt /proc/bus/input/devices

# calibration and settings the unit keeps (values only; per-unit, needed to map touch and pads)
run calibration.txt ls -l /root/data
show calibration.txt /root/data/TouchPanelCalibration.xml /root/data/PadCalibration.xml

# boot environment, without addresses or serials
command -v fw_printenv >/dev/null 2>&1 && \
    fw_printenv 2>&1 | grep -v -i 'ethaddr\|serial\|mac' | mask > "$OUT/bootenv.txt"

# 3. pack
echo "djs_capture: done $(date +%H:%M:%S 2>/dev/null)" >> "$LOG"
cp "$STICK/bootmenu.log" "$OUT/bootmenu.log" 2>/dev/null && sed -i -e 's/[0-9A-Fa-f][0-9A-Fa-f]\(:[0-9A-Fa-f][0-9A-Fa-f]\)\{5\}/XX:XX:XX:XX:XX:XX/g' "$OUT/bootmenu.log" 2>/dev/null
(cd "$STICK" && tar czf "djs_capture-$STAMP.tar.gz" "djs_capture-$STAMP") && echo "packed $STICK/djs_capture-$STAMP.tar.gz" >> "$LOG"
sync
exit 0
