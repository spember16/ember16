/* SPDX-License-Identifier: AGPL-3.0-only  -  [internal start] see e16upd.c. 0 = done; else msg says why */
#pragma once
#include <stddef.h>
#define E16U_SIZE 99495956L                 /* Pioneer DJ's 1.60 update; ours has the same */
#define E16U_NAME "TORAIZSP16.UPD"          /* the only name the unit's own update looks for, at the top of the stick; other files do not matter to it */
#define E16U_KEEP "PIONEER-1.60.UPD"        /* where the user's own file goes: installing it again (as E16U_NAME) undoes ours */
#define E16U_PART "SP16-1.60-NEW.part"
int e16u_ready(const char *file);              /* 1 = this is the finished one already */
int e16u_check(const char *file, char *msg, size_t ml);
int e16u_patch(const char *img, char *msg, size_t ml);
int e16u_seal(const char *file, char *msg, size_t ml);
