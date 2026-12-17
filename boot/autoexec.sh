#!/bin/sh
# Ember16 boot: the image's entry point (docs/BOOT_SPEC.md 2.1 / 2.3). Stock's decrypt_autoexec.sh runs it from the
# mounted image (cwd = the image root) as `./autoexec.sh <folder>` and WAITS: so copy what we need into RAM, start the
# runner detached (cwd /, so the image can be unmounted) and return at once. Our own script.
F=${1%/}
IMG=$(pwd)
S=/tmp/bootmenu
LOG="$F/bootmenu.log"
# log cap first (so this session's lines start the new file): keep one older copy, ~8 MB in all (the old launcher
# never trimmed its log: 43 MB)
[ -n "$F" ] && [ -f "$LOG" ] && [ "$(wc -c < "$LOG")" -gt 4194304 ] && mv -f "$LOG" "$LOG.1"
{
  echo "==== Ember16 boot image: $(date '+%Y-%m-%d %H:%M:%S') folder=$F image=$IMG uid=$(id -u 2>/dev/null)"
  if [ -z "$F" ] || [ ! -d "$F" ]; then echo "autoexec: no session folder"; exit 0; fi
  r=$(cat $S/runner.pid 2>/dev/null)
  if [ -n "$r" ] && kill -0 "$r" 2>/dev/null; then echo "autoexec: a session is running (runner $r): nothing to do"; exit 0; fi
  # a previous session's end log (written to RAM after a stick pull)
  [ -f $S/end.log ] && { echo "---- previous session's end:"; cat $S/end.log; rm -f $S/end.log; }
  # left-over global mounts of a runner that died: undo each once, lazily
  if [ -f $S/mounts ]; then mv -f $S/mounts $S/mounts.undo; while read -r m; do [ -n "$m" ] && umount -l "$m" 2>/dev/null && echo "autoexec: undid $m"; done < $S/mounts.undo; rm -f $S/mounts.undo; fi
  rm -f $S/request $S/choice.sh $S/child.pid $S/state $S/stick_gone $S/done $S/crashes $S/release_log $S/log_moved $S/log_moved.watch $S/watcher.pid $S/runner.caps
  mkdir -p $S/bin $S/apps $S/run
  cp "$IMG/ember16boot" $S/bin/ember16boot && chmod 755 $S/bin/ember16boot || { echo "autoexec: cannot copy the menu program"; exit 0; }
  cp "$IMG/runner.sh" "$IMG/ctl.sh" $S/ && chmod 755 $S/runner.sh $S/ctl.sh
  ln -sf $S/ctl.sh $S/bin/ctl
  echo "$LOG" > $S/log.path
  echo "$F" > $S/usb.path
  echo "autoexec: starting the runner"
} >> "$LOG" 2>&1
cd /
if command -v setsid >/dev/null 2>&1; then setsid $S/runner.sh "$LOG" "$F" < /dev/null >> "$LOG" 2>&1 &
else nohup $S/runner.sh "$LOG" "$F" < /dev/null >> "$LOG" 2>&1 & fi
exit 0
