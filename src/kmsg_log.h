// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
/* [silent] Linux's own messages in the app log: a unit without sound (2026-12-31) left no trace of the reason. Only
 * warnings, errors and lines about the sound hardware and the chip; never the command line (network address, MAC).
 * kmsg_step(): called about once a second from a normal thread; at most KMSG_MAX lines a session. */
#ifndef KMSG_LOG_H
#define KMSG_LOG_H
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define KMSG_MAX 160
/* one /dev/kmsg record "prio,seq,usec,flag;text\n key=..." -> 1 + the line in out, or 0 (not for the log) */
static int kmsg_line(const char *rec, char *out, size_t n)
{
    static const char *const never[] = { "mac", "sp16_ip", "command line", "ipaddr", "IP-Config" };
    static const char *const want[] = { "sdma", "-ssi", "ssi-", "asoc", "ak4", "audmux", "silicon rev", "sp16-audio" };
    const char *t = strchr(rec, ';');
    unsigned long prio, us; char low[256]; size_t i, k; int hit;
    if (!t || sscanf(rec, "%lu,%*u,%lu", &prio, &us) != 2) return 0;
    t++;
    for (i = 0; t[i] && t[i] != '\n' && i + 1 < sizeof low; i++) low[i] = (char)tolower((unsigned char)t[i]);
    low[i] = 0;
    for (k = 0; k < sizeof never / sizeof *never; k++) {
        char a[32]; size_t j; for (j = 0; never[k][j]; j++) a[j] = (char)tolower((unsigned char)never[k][j]);
        a[j] = 0; if (strstr(low, a)) return 0;
    }
    hit = (prio & 7) <= 4;
    for (k = 0; !hit && k < sizeof want / sizeof *want; k++) hit = strstr(low, want[k]) != NULL;
    if (!hit || !i) return 0;
    snprintf(out, n, "%lu.%03lu %.*s", us / 1000000, us / 1000 % 1000, (int)i, t);
    return 1;
}
static inline void kmsg_step(void)
{
    static int fd = -2, lines;
    char b[2048], o[320]; ssize_t r; int k;
    if (fd == -2) fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0 || lines > KMSG_MAX) return;
    for (k = 0; k < 2000 && lines <= KMSG_MAX; k++) {
        if ((r = read(fd, b, sizeof b - 1)) < 0) { if (errno == EPIPE) continue; return; }   /* EPIPE: old lines overwritten */
        if (!r) return;
        b[r] = 0;
        if (!kmsg_line(b, o, sizeof o)) continue;
        if (++lines > KMSG_MAX) fprintf(stderr, "[sp16-mod] app: linux: (no more lines this session)\n");
        else fprintf(stderr, "[sp16-mod] app: linux: %s\n", o);
    }
}
#endif
