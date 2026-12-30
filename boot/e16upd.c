/* SPDX-License-Identifier: AGPL-3.0-only
 * Copyright (C) 2026 the EMBER16 authors
 * [internal start] Turns the user's OWN copy of Pioneer DJ's 1.60 update into one that also starts the menu from the internal storage
 * (sp16boot/hook.sh, 13 lines in pdj/apl_start). We hand out no file of Pioneer's: this runs on the unit, on the file the user got from
 * Pioneer DJ, and the unit's own losetup opens it with the unit's own key (tools: boot/internal_prepare.sh); this program never sees a key.
 *   check FILE   is it exactly Pioneer's 1.60 update? (SHA-256)
 *   patch IMG    IMG = the opened update (an ISO 9660 image: the loop device). One member of /images/pdj.tar.gz changes, pdj/apl_start,
 *                and it keeps its size, so the tar around it stays byte for byte; the .gz is written where the old one was. Everything is
 *                checked before the first byte is written, and read back after.
 *   seal FILE    the update's CRC-32 trailer again, then the SHA-256 must be that of the result we tested. Else: not usable.
 * Same input, same zlib, same output: the fingerprints below decide, not trust. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include "e16install.h"
#include "e16upd.h"

#define UPD_SIZE   E16U_SIZE
#define UPD_SHA    "ff1cc60c4b6e2a3793196486826e78eb223e2f86cd95b5c968f6fca3ade537a4"
#define OUT_SHA    "e2c896b7d0828a742d1f84615b75564f74f0f35b9d0180f65e19e40444e56da6"
#define GZ_AT      (32217L * 2048L)          /* /images/pdj.tar.gz in 1.60's image */
#define GZ_SIZE    4561658u
#define TAR_SIZE   13015040u
#define APL_AT     13001216u
#define APL_SIZE   11550u
#define APL_CRC    0x3fcafc95u               /* stock's pdj/apl_start */
#define NEW_CRC    0x3583278eu               /* ours, before the padding: the file in use since 2026-12 */
static const long kRec[2] = { 103356L, 145796L };            /* its two directory records: extent LE BE, size LE BE */
static const char kAnchor[] = "\t\t/root/pdj/EP085_Main_R &\n";
static const char kHook[] =
#include "e16upd_hook.h"
;

#define FAIL(...) do { snprintf(msg, ml, __VA_ARGS__); goto out; } while (0)
static int rd(int fd, void *b, size_t n, long at) { size_t k = 0; while (k < n) { const ssize_t r = pread(fd, (char *)b + k, n - k, at + (long)k); if (r <= 0) return -1; k += (size_t)r; } return 0; }
static int wr(int fd, const void *b, size_t n, long at) { size_t k = 0; while (k < n) { const ssize_t r = pwrite(fd, (const char *)b + k, n - k, at + (long)k); if (r <= 0) return -1; k += (size_t)r; } return 0; }
static uint32_t le(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void both(uint8_t *p, uint32_t v) { int i; for (i = 0; i < 4; i++) { p[i] = (uint8_t)(v >> (8 * i)); p[4 + i] = (uint8_t)(v >> (24 - 8 * i)); } }

int e16u_ready(const char *file)
{
    char h[65]; struct stat st;
    return ! stat(file, &st) && st.st_size == UPD_SIZE && ! e16i_sha256_file(file, h) && ! strcmp(h, OUT_SHA);
}
int e16u_check(const char *file, char *msg, size_t ml)
{
    char h[65]; int r = -1; const int fd = open(file, O_RDONLY);
    if (fd < 0) FAIL("Cannot open %s (%s).", file, strerror(errno));
    if (lseek(fd, 0, SEEK_END) != UPD_SIZE) FAIL("This is not Pioneer DJ's 1.60 update (its size is different).");
    if (e16i_sha256_file(file, h)) FAIL("The update could not be read completely.");
    if (strcmp(h, UPD_SHA)) FAIL("This is not Pioneer DJ's unchanged 1.60 update, or the copy is damaged.");
    r = 0;
out:
    if (fd >= 0) close(fd);
    return r;
}

/* stock's script without its whole-line comments (not the first line, nothing inside a here-document: blank lines there are answers
 * for fdisk), our lines after the one that starts the application, padded with one comment line to stock's size */
static int make_script(const uint8_t *old, uint8_t *out, char *msg, size_t ml)
{
    size_t i = 0, n = 0; int line = 0, anchors = 0, here = 0; char tag[64] = "";
    const size_t hook = strlen(kHook), al = strlen(kAnchor);
    while (i < APL_SIZE) {
        size_t e = i, s = i, len; const char *hd = NULL;
        while (e < APL_SIZE && old[e] != '\n') e++;
        if (e < APL_SIZE) e++;
        len = e - i; while (s < e && (old[s] == ' ' || old[s] == '\t')) s++;
        if (here) {
            size_t a = s, b = e; while (b > a && (old[b - 1] == '\n' || old[b - 1] == ' ' || old[b - 1] == '\t' || old[b - 1] == '\r')) b--;
            if (b - a == strlen(tag) && !memcmp(old + a, tag, b - a)) here = 0;
        } else if (line > 0 && s < e && old[s] == '#') { i = e; line++; continue; }
        else {
            size_t k; for (k = i; k + 1 < e; k++) if (old[k] == '<' && old[k + 1] == '<') { hd = (const char *)old + k + 2; break; }
            if (hd) { const char *q = hd, *end = (const char *)old + e; size_t t = 0; while (q < end && strchr(" \t\\-'\"", *q)) q++; while (q < end && !strchr(" \t\r\n'\"", *q) && t < sizeof tag - 1) tag[t++] = *q++; tag[t] = 0; here = t > 0; }
        }
        if (n + len > APL_SIZE) { snprintf(msg, ml, "The start script is not the expected one."); return -1; }
        memcpy(out + n, old + i, len); n += len;
        if (len == al && !memcmp(old + i, kAnchor, al)) { anchors++; if (n + hook > APL_SIZE) { snprintf(msg, ml, "No room in the start script."); return -1; } memcpy(out + n, kHook, hook); n += hook; }
        i = e; line++;
    }
    if (anchors != 1 || crc32(0, out, (uInt)n) != NEW_CRC) { snprintf(msg, ml, "The changed start script is not the tested one: nothing was written."); return -1; }
    if (APL_SIZE - n < 2) { snprintf(msg, ml, "No room in the start script."); return -1; }
    out[n++] = '#'; while (n < APL_SIZE - 1) out[n++] = '-'; out[n] = '\n';
    return 0;
}

int e16u_patch(const char *img, char *msg, size_t ml)
{
    uint8_t *gz = NULL, *tar = NULL, *ngz = NULL, *back = NULL, rec[2][16], scr[APL_SIZE]; z_stream z; int i, r = -1, zi = 0, zd = 0; uint32_t nn = 0;
    const int fd = open(img, O_RDWR);
    if (fd < 0) FAIL("Cannot open the update's image (%s).", strerror(errno));
    if (!(gz = malloc(GZ_SIZE)) || !(ngz = calloc(1, GZ_SIZE)) || !(back = malloc(GZ_SIZE)) || !(tar = malloc(TAR_SIZE))) FAIL("Not enough memory.");
    if (rd(fd, gz, GZ_SIZE, GZ_AT)) FAIL("The update could not be read.");
    for (i = 0; i < 2; i++) if (rd(fd, rec[i], 16, kRec[i]) || le(rec[i]) != (uint32_t)(GZ_AT / 2048) || le(rec[i] + 8) != GZ_SIZE) FAIL("The update's contents are not where 1.60 has them.");
    memset(&z, 0, sizeof z); if (inflateInit2(&z, 31) != Z_OK) FAIL("zlib"); zi = 1;
    z.next_in = gz; z.avail_in = GZ_SIZE; z.next_out = tar; z.avail_out = TAR_SIZE;
    if (inflate(&z, Z_FINISH) != Z_STREAM_END || z.total_out != TAR_SIZE) FAIL("The update's program archive could not be unpacked.");
    inflateEnd(&z); zi = 0;
    if (strcmp((const char *)tar + APL_AT - 512, "pdj/apl_start") || crc32(0, tar + APL_AT, APL_SIZE) != APL_CRC) FAIL("The update's start script is not 1.60's.");
    if (make_script(tar + APL_AT, scr, msg, ml)) goto out;
    memcpy(tar + APL_AT, scr, APL_SIZE);
    memset(&z, 0, sizeof z); if (deflateInit2(&z, 9, Z_DEFLATED, 31, 9, Z_DEFAULT_STRATEGY) != Z_OK) FAIL("zlib"); zd = 1;
    z.next_in = tar; z.avail_in = TAR_SIZE; z.next_out = ngz; z.avail_out = GZ_SIZE;
    if (deflate(&z, Z_FINISH) != Z_STREAM_END) FAIL("The changed archive is larger than the unit reads at its start: nothing was written.");
    nn = (uint32_t)z.total_out;
    for (i = 0; i < 2; i++) both(rec[i] + 8, nn);
    if (wr(fd, ngz, GZ_SIZE, GZ_AT)) FAIL("Writing failed (%s).", strerror(errno));           /* the rest of the old one = zeros */
    for (i = 0; i < 2; i++) if (wr(fd, rec[i], 16, kRec[i])) FAIL("Writing failed (%s).", strerror(errno));
    if (fsync(fd)) FAIL("Writing failed (%s).", strerror(errno));
    if (rd(fd, back, GZ_SIZE, GZ_AT) || memcmp(back, ngz, GZ_SIZE)) FAIL("What was written does not read back the same.");
    r = 0;
out:
    if (zi) inflateEnd(&z);
    if (zd) deflateEnd(&z);
    free(gz); free(tar); free(ngz); free(back); if (fd >= 0) close(fd);
    return r;
}

int e16u_seal(const char *file, char *msg, size_t ml)
{
    uint8_t *b = NULL, t[20]; char h[65]; long at = 0; uint32_t crc = 0; int r = -1, i; const long body = UPD_SIZE - 20;
    const int fd = open(file, O_RDWR);
    if (fd < 0) FAIL("Cannot open the new update (%s).", strerror(errno));
    if (lseek(fd, 0, SEEK_END) != UPD_SIZE || !(b = malloc(1 << 20))) FAIL("The new update has the wrong size.");
    while (at < body) { const size_t n = (size_t)(body - at < 1 << 20 ? body - at : 1 << 20); if (rd(fd, b, n, at)) FAIL("The new update could not be read."); crc = (uint32_t)crc32(crc, b, (uInt)n); at += (long)n; }
    if (rd(fd, t, 20, body) || memcmp(t, "LIVESAMPLER1.60", 16)) FAIL("The new update has no 1.60 mark.");
    for (i = 0; i < 4; i++) t[16 + i] = (uint8_t)(crc >> (8 * i));
    if (wr(fd, t, 20, body) || fsync(fd)) FAIL("Writing failed (%s).", strerror(errno));
    if (e16i_sha256_file(file, h)) FAIL("The new update could not be read.");
    if (strcmp(h, OUT_SHA)) FAIL("The new update is not the tested one (%.12s): do not install it.", h);
    r = 0;
out:
    free(b); if (fd >= 0) close(fd);
    return r;
}
