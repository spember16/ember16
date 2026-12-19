/* djscap: the small ARM helper of the DJS-1000 capture kit (tools/djs_capture/README.md).
 *
 * Why a program and not only a script: the community boot menu lists ARM executables only, so this is the entry it
 * starts. It runs djs_capture.sh next to it, and it does the two reads a shell cannot do well:
 *
 *   djscap                       (started by the boot menu) run djs_capture.sh from the app folder, log on the stick
 *   djscap --fbinfo              print the framebuffer's FBIOGET_VSCREENINFO / FBIOGET_FSCREENINFO (read-only ioctls)
 *   djscap --panel OUT SECONDS   record the panel MCU's RX frames (128 bytes each) for SECONDS into OUT
 *   djscap --panel OUT SECONDS --setup   the same, but if no frame comes in the first 2 s, start the exchange the
 *                                way the boot menu does on a DJS-1000 (timer off, 32-bit words, 128 bytes, endian 1,
 *                                2 ms, timer on). Opt-in (panel_setup=1 in djs_capture.conf): it changes the running
 *                                state of the panel driver (RAM only, gone at the next power-on), never the flash.
 *
 * READ-ONLY by design. --panel opens /dev/subucom_spi0.1, logs the driver's settings with the read-only GET ioctls
 * (timer, interval, word size, reply length) and then only poll()s and read()s it: no TX frame, no timer change. On the DJS-1000 the boot menu leaves the panel exchange running when it hands over (its docs/usage.md),
 * so frames arrive; if they do not, the file stays short and that is itself the answer. It never opens /dev/gpiodrv,
 * /dev/watchdog, a backlight device or any codec register file, and never writes outside the output folder.
 *
 * Record format (OUT): per frame 8 bytes little-endian microseconds since start, then the 128 raw bytes.
 *
 * Build: tools/djs_capture/build.sh (armel, soft-float ABI, old glibc, as the unit's userland needs).
 * SPDX-License-Identifier: AGPL-3.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define PANEL_DEV "/dev/subucom_spi0.1"
#define FRAME 128

static uint64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

static uint16_t crc_x25(const uint8_t *d, int n)
{
    uint16_t c = 0xffff;
    for (int i = 0; i < n; i++) {
        c ^= d[i];
        for (int k = 0; k < 8; k++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0x8408) : (uint16_t)(c >> 1);
    }
    return (uint16_t)~c;
}

static int fbinfo(void)
{
    const char *devs[] = {"/dev/fb0", "/dev/fb1", "/dev/fb2"};
    for (int i = 0; i < 3; i++) {
        struct fb_var_screeninfo v;
        struct fb_fix_screeninfo f;
        int fd = open(devs[i], O_RDONLY);
        if (fd < 0) { printf("%s: cannot open: %s\n", devs[i], strerror(errno)); continue; }
        memset(&v, 0, sizeof v);
        memset(&f, 0, sizeof f);
        if (ioctl(fd, FBIOGET_VSCREENINFO, &v) == 0)
            printf("%s: var xres=%u yres=%u xres_virtual=%u yres_virtual=%u xoffset=%u yoffset=%u bpp=%u "
                   "red=%u/%u green=%u/%u blue=%u/%u transp=%u/%u pixclock=%u left=%u right=%u upper=%u lower=%u "
                   "hsync=%u vsync=%u width_mm=%u height_mm=%u rotate=%u\n",
                   devs[i], v.xres, v.yres, v.xres_virtual, v.yres_virtual, v.xoffset, v.yoffset, v.bits_per_pixel,
                   v.red.offset, v.red.length, v.green.offset, v.green.length, v.blue.offset, v.blue.length,
                   v.transp.offset, v.transp.length, v.pixclock, v.left_margin, v.right_margin, v.upper_margin,
                   v.lower_margin, v.hsync_len, v.vsync_len, v.width, v.height, v.rotate);
        else
            printf("%s: FBIOGET_VSCREENINFO failed: %s\n", devs[i], strerror(errno));
        if (ioctl(fd, FBIOGET_FSCREENINFO, &f) == 0)
            printf("%s: fix id=%.16s smem_len=%u line_length=%u type=%u visual=%u\n", devs[i], f.id, f.smem_len,
                   f.line_length, f.type, f.visual);
        close(fd);
    }
    return 0;
}

/* subucom_spi.h ioctls (Pioneer's GPL driver, as documented by the emulator and the boot menu) */
#define REQ_SET_TIMER 0x40017001UL
#define REQ_GET_TIMER 0x80017001UL
#define REQ_SET_INTERVAL 0x40047002UL
#define REQ_GET_INTERVAL 0x80047002UL
#define REQ_SET_BITS 0x40027003UL
#define REQ_GET_BITS 0x80027003UL
#define REQ_SET_BYTES 0x40047004UL
#define REQ_GET_BYTES 0x80047004UL
#define REQ_SET_ENDIAN 0x40017009UL

static void panel_settings(int fd, const char *when)
{
    uint32_t timer = 0, interval = 0, bits = 0, bytes = 0;
    int a = ioctl(fd, REQ_GET_TIMER, &timer), b = ioctl(fd, REQ_GET_INTERVAL, &interval);
    int c = ioctl(fd, REQ_GET_BITS, &bits), d = ioctl(fd, REQ_GET_BYTES, &bytes);
    printf("panel %s: timer=%u%s interval=%u ms%s bits=%u%s rx bytes=%u%s\n", when, timer & 0xff, a ? "(?)" : "",
           interval, b ? "(?)" : "", bits & 0xffff, c ? "(?)" : "", bytes, d ? "(?)" : "");
}

static void panel_start(int fd)
{
    uint8_t off = 0, on = 1, endian = 1;
    uint16_t bits = 32;
    uint32_t bytes = FRAME, interval = 2;
    ioctl(fd, REQ_SET_TIMER, &off);
    ioctl(fd, REQ_SET_BITS, &bits);
    ioctl(fd, REQ_SET_ENDIAN, &endian);
    ioctl(fd, REQ_SET_BYTES, &bytes);
    ioctl(fd, REQ_SET_INTERVAL, &interval);
    ioctl(fd, REQ_SET_TIMER, &on);
    printf("panel: no frames in 2 s: exchange started as the boot menu does (2 ms, 32-bit, 128 bytes)\n");
}

static int panel(const char *out, int seconds, int setup)
{
    uint8_t f[FRAME];
    long frames = 0, bad = 0, timeouts = 0;
    FILE *o;
    int fd = open(PANEL_DEV, setup ? O_RDWR : O_RDONLY);  /* as the stock app opens it (no O_NONBLOCK: poll() paces) */
    if (fd < 0 && setup) {
        printf("panel: read-write open refused (%s), recording read-only\n", strerror(errno));
        setup = 0;
        fd = open(PANEL_DEV, O_RDONLY);
    }
    if (fd < 0) { printf("panel: cannot open %s: %s\n", PANEL_DEV, strerror(errno)); return 1; }
    panel_settings(fd, "at start");
    fflush(stdout);
    o = fopen(out, "wb");
    if (!o) { printf("panel: cannot write %s: %s\n", out, strerror(errno)); close(fd); return 1; }
    const uint64_t t0 = now_us(), end = t0 + (uint64_t)seconds * 1000000u;
    uint64_t last = 0;
    int started = 0;
    while (now_us() < end) {
        if (setup && !started && frames == 0 && now_us() - t0 > 2000000u) { panel_start(fd); started = 1; }
        struct pollfd p = {fd, POLLIN, 0};
        int r = poll(&p, 1, 100);
        if (r == 0) { timeouts++; continue; }
        if (r < 0) { if (errno == EINTR) continue; break; }
        ssize_t n = read(fd, f, sizeof f);
        uint64_t t = now_us();
        if (n != FRAME) { bad++; usleep(1000); continue; }
        if (t - last < 1000) usleep(1000);              /* never spin: a driver whose poll is always ready */
        last = t;
        if (f[0] != 0x01 || crc_x25(f, 124) != (uint16_t)(f[124] | f[125] << 8)) bad++;
        uint64_t rel = t - t0;
        uint8_t ts[8];
        for (int i = 0; i < 8; i++) ts[i] = (uint8_t)(rel >> (8 * i));
        fwrite(ts, 1, 8, o);
        fwrite(f, 1, FRAME, o);
        frames++;
    }
    fclose(o);
    panel_settings(fd, "at end");
    close(fd);
    printf("panel: %ld frames (%ld bad header/CRC), %ld poll timeouts in %d s\n", frames, bad, timeouts, seconds);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "--fbinfo")) return fbinfo();
    if (argc >= 4 && !strcmp(argv[1], "--panel"))
        return panel(argv[2], atoi(argv[3]) > 0 ? atoi(argv[3]) : 60, argc >= 5 && !strcmp(argv[4], "--setup"));
    if (argc >= 2) { fprintf(stderr, "usage: djscap [--fbinfo | --panel OUT SECONDS [--setup]]\n"); return 2; }

    /* started by the boot menu: find djs_capture.sh beside this program (the app folder on the stick) */
    char self[512], script[600];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    const char *dir = getenv("BOOTMENU_APP_DIR");
    if (n > 0) {
        self[n] = 0;
        setenv("DJSCAP", self, 1);                       /* the script runs this copy: the boot menu may have copied it
                                                            to RAM under another name (run_from=ram: <id>.bin), and a FAT
                                                            stick has no exec bit */
        char *slash = strrchr(self, '/');
        if (slash) *slash = 0;
    } else
        snprintf(self, sizeof self, ".");
    snprintf(script, sizeof script, "%s/djs_capture.sh", dir && *dir ? dir : self);
    if (access(script, R_OK) != 0) {
        const char *stick = getenv("BOOTMENU_STICK");
        snprintf(script, sizeof script, "%s/apps/djscap/djs_capture.sh", stick ? stick : "");
    }
    execl("/bin/sh", "sh", script, (char *)NULL);
    perror("djscap: cannot run djs_capture.sh");
    return 127;
}
