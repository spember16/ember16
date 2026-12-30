#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# [ownassets] Build EMBER16's own asset set (docs/ASSETS_PLAN.md): assets/ (SVG, text labels, palette, layouts, font)
# -> build/own_assets/ (picture/<id>.png, layout/<id>.lay, colors.csv, tokens.csv, font/ember16.ttf, manifest_out.csv)
# and build/own_assets/day/ (the same set in the palette's DAY values).
# usage: tools/assets_build.sh [--check-stock <skin16 dir>]   (Mac; JUCE objects as tools/uisweep_test.sh)
set -e
cd "$(dirname "$0")/.."
J=$HOME/code/juce-9/modules
D="-DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 -DJUCE_STANDALONE_APPLICATION=1 -DJUCE_USE_CURL=0 -DJUCE_USE_FLAC=0 -DJUCE_USE_OGGVORBIS=0 -DJUCE_USE_OPUS=0 -DJUCE_USE_MP3AUDIOFORMAT=0 -DJUCE_USE_LAME_AUDIO_FORMAT=0 -DJUCE_USE_WINDOWS_MEDIA_FORMAT=0 -DJUCE_MODULE_AVAILABLE_juce_core=1 -DJUCE_MODULE_AVAILABLE_juce_events=1 -DJUCE_MODULE_AVAILABLE_juce_data_structures=1 -DJUCE_MODULE_AVAILABLE_juce_audio_basics=1 -DJUCE_MODULE_AVAILABLE_juce_audio_formats=1 -DNDEBUG=1"
F="-std=c++17 -O1 -I$J -Itools/mac_juce_gui $D -DJUCE_MODULE_AVAILABLE_juce_graphics=1 -DJUCE_MODULE_AVAILABLE_juce_gui_basics=1"
G=build/macgui
B=build/mac/assets_render
if [ ! -x $B ] || [ tools/assets_render.cpp -nt $B ]; then
  if [ ! -f $G/juce_core.o ]; then                      # [protect] the JUCE Mac objects, as tools/uisweep_test.sh makes them
    mkdir -p $G
    for m in juce_core juce_events juce_data_structures juce_audio_basics juce_audio_formats juce_graphics juce_gui_basics; do
      o=$G/$m.o; [ -f $o ] || { echo "compile $m"; clang++ $F -x objective-c++ -c $J/$m/$m.mm -o $o 2>&1 | grep -v warning | head -20; }
    done
    for src in $J/juce_graphics/*.c $J/juce_graphics/juce_graphics_Harfbuzz.cpp; do
      case "$src" in *avx2*|*sse41*) continue;; esac
      o=$G/juce_g_$(basename "$src" | sed "s/\.[a-z]*$//").o
      [ -f $o ] || { echo "compile $(basename $src)"; case "$src" in *.c) clang -O1 -w $D -I$J -Itools/mac_juce_gui -c "$src" -o $o;; *) clang++ $F -w -c "$src" -o $o;; esac; }
    done
    for n in 2 3 4 5; do o=$G/juce_gui_basics_$n.o; [ -f $o ] || { echo "compile gui_basics_$n"; clang++ $F -x objective-c++ -w -c $J/juce_gui_basics/juce_gui_basics_$n.cpp -o $o; }; done
    [ -f $G/juce_core_ct.o ] || clang++ $F -c $J/juce_core/juce_core_CompilationTime.cpp -o $G/juce_core_ct.o
  fi
  mkdir -p build/mac
  clang++ $F -w -c tools/assets_render.cpp -o $B.o
  clang++ -o $B $B.o $G/juce_*.o -framework Foundation -framework AppKit -framework CoreAudio -framework AudioToolbox -framework CoreMIDI -framework Accelerate -framework IOKit -framework Security -framework SystemConfiguration -framework CoreImage -framework CoreText -framework CoreGraphics -framework QuartzCore -lz
fi
python3 tools/assets_build.py --render $B "$@"
python3 tools/assets_build.py --render $B --variant day --out build/own_assets/day "$@"   # THEME DAY: the light set
