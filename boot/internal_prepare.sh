#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# [internal start] usage: internal_prepare.sh <menu program> <copy of the 1.60 update>
# Opens the copy as the unit opens an autoexec.bin (its own losetup, its own key file, which only losetup reads) and has the menu
# program change the one file in it. The original update and the unit stay as they are.
P=$1; F=$2; K=/usr/local/pdj/aes256.key
[ -x "$P" ] && [ -f "$F" ] && [ -f $K ] || { echo "prepare: something is missing (program, copy or key file)"; exit 2; }
grep -q "^cryptoloop" /proc/modules || modprobe cryptoloop
N=""; losetup 2>&1 | grep -q -- "-N" && N=-N
r=3
for d in /dev/loop[0-7]; do
  losetup $d > /dev/null 2>&1 && continue            # in use
  if cat $K | losetup -e aes $N -p 0 $d "$F"; then
    echo "prepare: opened on $d"
    "$P" upd-patch $d; r=$?
    sync; losetup -d $d || { sleep 1; losetup -d $d; }
    break
  fi
done
[ $r = 3 ] && echo "prepare: no free loop device could open it"
exit $r
