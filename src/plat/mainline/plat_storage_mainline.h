/* [plat] mainline (Linux 6.12) backend of plat_storage.h. The paths are the STOCK strings (/root/data, /mnt/emmc,
 * /media/usb1/sda1), so every "PLAT_DATA_DIR "/x"" literal stays as it is AND every path saved in the shared data
 * folder (resume record, last project, sample references) opens on both kernels. plat_storage_prepare() makes them
 * real at start-up, in the 6.12 initramfs's RAM root (nothing on any disk), from the boot contract's environment (6.4:
 * HOME = the data folder, BOOTMENU_STICK = the session folder on the volume the 6.12 init mounted at /mnt/sp16):
 *   the session volume (/mnt/sp16) is bind-mounted where stock has it: /mnt/emmc for the eMMC (mmcblk*), or
 *   /media/usb1/sda1 for a stick (sd*). A bind shows in /proc/mounts, so standby's read-only remount finds it (same
 *   superblock: the 6.12 init's own remount of /mnt/sp16 covers it too). Our own environment (HOME,
 *   BOOTMENU_STICK, BOOTMENU_APP_DIR) is rewritten to the stock-style path, so the session tests (bootmenu::onEmmc)
 *   and logs read as on stock. A failed bind falls back to a symlink (logged).
 *   /root/data -> $HOME (symlink): settings, projects, calibration copies
 *   /root/gui  -> $HOME/stock-gui (symlink, when that copy exists): the unit's own skin pictures + font, copied by
 *                 stock EMBER16 (juce/app/UnitMirror.h); never shipped in a package
 * The 6.12 init mounts only the session's volume: in an eMMC session there is no stick, in a stick session no eMMC. */
#ifndef SP16_PLAT_STORAGE_MAINLINE_H
#define SP16_PLAT_STORAGE_MAINLINE_H
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#ifdef __linux__
#include <sys/mount.h>
#endif

#define PLAT_DATA_DIR "/root/data"
#define PLAT_EMMC_DIR "/mnt/emmc"
#define PLAT_MEDIA_DIR "/media/"
#define PLAT_STICK_DIR "/media/usb1/sda1"
#define PLAT_GUI_DIR "/root/gui"
#define PLAT_SESSION_MOUNT "/mnt/sp16"                  /* where the 6.12 init mounted the session volume */

/* link -> target unless `link` is something other than a symlink (then left alone); 0 = the link is in place */
static inline int plat_storage_link(const char *target, const char *link)
{
    struct stat st;
    char cur[512];
    ssize_t n;
    if (lstat(link, &st) == 0) {
        if (!S_ISLNK(st.st_mode)) { fprintf(stderr, "[sp16-mod] app: storage (6.12): %s exists and is not a link: left as it is\n", link); return -1; }
        n = readlink(link, cur, sizeof cur - 1);
        if (n > 0) { cur[n] = 0; if (!strcmp(cur, target)) return 0; }
        if (unlink(link) != 0) return -1;
    }
    if (symlink(target, link) != 0) { fprintf(stderr, "[sp16-mod] app: storage (6.12): %s -> %s: %s\n", link, target, strerror(errno)); return -1; }
    fprintf(stderr, "[sp16-mod] app: storage (6.12): %s -> %s\n", link, target);
    return 0;
}

/* the device mounted at mnt (from /proc/mounts), "" if none */
static inline void plat_storage_mount_dev(const char *mnt, char *dev, size_t len)
{
    FILE *f = fopen("/proc/mounts", "r");
    char line[512], d[256], m[256];
    dev[0] = 0;
    if (!f) return;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "%255s %255s", d, m) == 2 && !strcmp(m, mnt)) { snprintf(dev, len, "%s", d); break; }
    fclose(f);
}

/* env NAME: a value starting with `from` gets `to` instead (our own process environment only) */
static inline void plat_storage_env_rebase(const char *name, const char *from, const char *to)
{
    const char *v = getenv(name);
    const size_t n = strlen(from);
    char nv[1024];
    if (!v || strncmp(v, from, n) != 0 || (v[n] != 0 && v[n] != '/')) return;
    snprintf(nv, sizeof nv, "%s%s", to, v + n);
    setenv(name, nv, 1);
}

/* the session volume at the stock place: bind mount (fallback: symlink); 0 = in place */
static inline int plat_storage_place(const char *at)
{
    char parent[256], *sl;
    snprintf(parent, sizeof parent, "%s", at);
    if ((sl = strrchr(parent, '/')) != NULL && sl != parent) { *sl = 0; if (!strcmp(parent, "/media/usb1")) mkdir("/media", 0755); mkdir(parent, 0755); }
    mkdir(at, 0755);
#ifdef __linux__
    if (mount(PLAT_SESSION_MOUNT, at, NULL, MS_BIND, NULL) == 0) {
        fprintf(stderr, "[sp16-mod] app: storage (6.12): %s bound at %s (the stock path)\n", PLAT_SESSION_MOUNT, at);
        return 0;
    }
    fprintf(stderr, "[sp16-mod] app: storage (6.12): bind %s at %s: %s: a symlink instead\n", PLAT_SESSION_MOUNT, at, strerror(errno));
#endif
    rmdir(at);
    return plat_storage_link(PLAT_SESSION_MOUNT, at);
}

static inline void plat_storage_prepare(void)
{
    const char *home, *k = getenv("BOOTMENU_KERNEL");
    char dev[256], gui[512];
    const char *at = NULL;
    struct stat st;
    if (!k || strcmp(k, "6.12") != 0) { fprintf(stderr, "[sp16-mod] app: storage (6.12): BOOTMENU_KERNEL is not 6.12: nothing prepared\n"); return; }
    plat_storage_mount_dev(PLAT_SESSION_MOUNT, dev, sizeof dev);
    fprintf(stderr, "[sp16-mod] app: storage (6.12): %s = %s\n", PLAT_SESSION_MOUNT, dev[0] ? dev : "(not mounted)");
    if (!strncmp(dev, "/dev/mmcblk", 11)) at = PLAT_EMMC_DIR;
    else if (!strncmp(dev, "/dev/sd", 7)) at = PLAT_STICK_DIR;
    if (at && plat_storage_place(at) == 0) {
        plat_storage_env_rebase("HOME", PLAT_SESSION_MOUNT, at);
        plat_storage_env_rebase("BOOTMENU_STICK", PLAT_SESSION_MOUNT, at);
        plat_storage_env_rebase("BOOTMENU_APP_DIR", PLAT_SESSION_MOUNT, at);
    }
    home = getenv("HOME");
    if (!home || home[0] != '/' || stat(home, &st) != 0 || !S_ISDIR(st.st_mode)) {
        fprintf(stderr, "[sp16-mod] app: storage (6.12): HOME \"%s\" is not a folder: no data folder\n", home ? home : "");
        return;
    }
    mkdir("/root", 0700);
    plat_storage_link(home, PLAT_DATA_DIR);
    snprintf(gui, sizeof gui, "%s/stock-gui", home);
    if (stat(gui, &st) == 0 && S_ISDIR(st.st_mode)) plat_storage_link(gui, PLAT_GUI_DIR);
    else fprintf(stderr, "[sp16-mod] app: storage (6.12): no %s (start EMBER16 once on stock from this session: it copies the "
                         "unit's skin and font there): no pictures, no font\n", gui);
}

#endif
