# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# [sharedmenu] What EMBER16 puts in order on a stick with the shared start menu, sourced by run.sh before the program (6.12
# init: BusyBox ash, BOOTMENU_STICK = the top of the stick, HOME = its data/ember16). It may set HOME. Nothing here may stop
# the start. Rules (hdslave's STICK.md, 8.1): settings of an older version are copied, never moved or deleted.
#   1. data/ember16 is new and sp16app-data (1.x, 2.0.0, 2.0.1) is there: its settings are copied, once, all or nothing
#   2. bootmenu.conf / bootmenu.default still name an older folder of EMBER16's as what starts by itself: the new name
#   3. from the second start on: the folder of 2.0.0 / 2.0.1 (apps/sp16app612) goes to the start menu's replaced/ folder
#   4. k612.menu (the menu at once after a quit), and the empty folders Plugins and updates
e16_say() { echo "setup: $*" >&2; }
e16_has() {        # anything in folder $1 but logs and hidden files
    for e16_f in "$1"/*; do
        case "$e16_f" in *.log|*.log.[0-9]|*/started) continue ;; esac
        [ -e "$e16_f" ] && return 0
    done
    return 1
}
e16_put() {        # file $1 with the text $2, whole or not at all
    printf '%s\n' "$2" > "$1.e16new" 2>/dev/null && mv -f "$1.e16new" "$1" 2>/dev/null && return 0
    rm -f "$1.e16new" 2>/dev/null; return 1
}
e16_setup() {
    S=$BOOTMENU_STICK; H=$S/data/ember16
    [ -n "$S" ] && [ "$HOME" = "$H" ] || return 0
    # ---- 1. settings
    rm -rf "$S/data/ember16.new" 2>/dev/null
    if ! e16_has "$H" && [ -d "$S/data/ember16.old" ]; then     # cut between the two renames below
        rmdir "$H" 2>/dev/null; mv "$S/data/ember16.old" "$H" 2>/dev/null
    fi
    if ! e16_has "$H" && e16_has "$S/sp16app-data"; then
        e16_ok=1; N=$S/data/ember16.new
        mkdir -p "$N" || e16_ok=0
        for e16_f in "$S"/sp16app-data/*; do
            [ $e16_ok = 1 ] || break
            case "$e16_f" in *.log|*.log.[0-9]) continue ;; esac
            cp -r "$e16_f" "$N/" 2>/dev/null || e16_ok=0
        done
        for e16_f in "$S"/sp16app-data/*; do                    # read back: every file is there and the same
            [ $e16_ok = 1 ] && [ -f "$e16_f" ] || continue
            case "$e16_f" in *.log|*.log.[0-9]) continue ;; esac
            cmp -s "$e16_f" "$N/${e16_f##*/}" || e16_ok=0
        done
        sync
        if [ $e16_ok = 1 ]; then
            mv "$H" "$S/data/ember16.old" 2>/dev/null
            if mv "$N" "$H" 2>/dev/null; then e16_say "the settings of sp16app-data are copied to data/ember16"
            else e16_ok=0; mv "$S/data/ember16.old" "$H" 2>/dev/null; fi
        fi
        rm -rf "$S/data/ember16.old" "$N" 2>/dev/null
        if [ $e16_ok = 0 ]; then                                # a full stick: go on in the old folder, try again next time
            e16_say "the settings could not be copied (is the stick full?): sp16app-data is used"
            export HOME="$S/sp16app-data"
        fi
    fi
    # ---- 2. what starts by itself
    C=$S/bootmenu.conf; D0=""
    [ -f "$S/bootmenu.default" ] && read -r D0 < "$S/bootmenu.default" 2>/dev/null
    D0=${D0%%@*}; D0=$(printf '%s' "$D0" | tr -d '\r')
    case "$D0" in sp16app612) D0=ember16 ;; *[!a-z0-9_-]*) D0="" ;; esac
    [ "$D0" = ember16 ] || [ "$D0" = none ] || [ -z "$D0" ] || [ -d "$S/apps/$D0" ] || [ -f "$S/$D0" ] || D0=""
    if [ -n "$D0" ] || grep -q '^default=sp16app612' "$C" 2>/dev/null; then
        [ -n "$D0" ] || D0=ember16
        if grep -q '^default=' "$C" 2>/dev/null; then T=$(sed "s/^default=.*/default=$D0/" "$C"); else T="default=$D0
$(cat "$C" 2>/dev/null)"; fi
        e16_put "$C" "$T" && rm -f "$S/bootmenu.default" && e16_say "starts by itself: $D0"
    fi
    # ---- 3. the older folder. At the first start it stays: the new one has not shown that it runs
    O=$S/apps/sp16app612
    if [ -f "$H/started" ] && [ -f "$O/app.ini" ] && grep -q '^name=EMBER16' "$O/app.ini"; then
        R=$S/data/bootmenu/replaced/apps
        if [ -d "$O/bin" ]; then mkdir -p "$R" && rm -rf "$R/sp16app612" && mv "$O" "$R/sp16app612" && e16_say "apps/sp16app612 is in data/bootmenu/replaced/apps now"
        else rm -f "$O/app.ini" "$O/run.sh" "$O/package.txt"; rmdir "$O"; fi
    fi
    [ "$HOME" = "$H" ] && [ ! -f "$H/started" ] && e16_put "$H/started" "EMBER16 ran from here"
    # ---- 4.
    [ -d "$S/apps/bootmenu612" ] && [ ! -f "$S/k612.menu" ] && e16_put "$S/k612.menu" bootmenu612
    mkdir "$S/Plugins" "$S/updates" 2>/dev/null
    sync
    return 0
}
e16_setup || :
