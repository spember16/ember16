#!/bin/sh
# [splash] Build and run tools/splash_still.cpp on the Mac against JUCE 9: EMBER16's boot-menu splash (app.ini splash=),
# a still of juce/app/Splash.h's first frame, as an 800x480 24-bit BMP.
#   usage: tools/splash_still.sh OUT.bmp "build Dec 17 2026" [package]     (font: ${PRIV:-private}/decker.ttf)
set -e
OUT=${1:?usage: tools/splash_still.sh OUT.bmp VERSION_LINE [package]}; shift
case "$OUT" in /*) ;; *) OUT=$PWD/$OUT;; esac
cd "$(dirname "$0")/.."
J=$HOME/code/juce-9/modules
L=$HOME/code/ableton-link
D="-DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 -DJUCE_STANDALONE_APPLICATION=1 -DJUCE_USE_CURL=0 -DJUCE_USE_FLAC=0 -DJUCE_USE_OGGVORBIS=0 -DJUCE_USE_OPUS=0 -DJUCE_USE_MP3AUDIOFORMAT=0 -DJUCE_USE_LAME_AUDIO_FORMAT=0 -DJUCE_USE_WINDOWS_MEDIA_FORMAT=0 -DJUCE_MODULE_AVAILABLE_juce_core=1 -DJUCE_MODULE_AVAILABLE_juce_events=1 -DJUCE_MODULE_AVAILABLE_juce_data_structures=1 -DJUCE_MODULE_AVAILABLE_juce_audio_basics=1 -DJUCE_MODULE_AVAILABLE_juce_audio_formats=1 -DNDEBUG=1"
F="-std=c++17 -O1 -I$J -Itools/mac_juce $D -DJUCE_MODULE_AVAILABLE_juce_graphics=1"
mkdir -p build/mac build/macg
for m in juce_core juce_events juce_data_structures juce_audio_basics juce_audio_formats juce_graphics; do
  o=build/macg/$m.o
  [ -f $o ] || { echo "compile $m"; clang++ $F -x objective-c++ -c $J/$m/$m.mm -o $o 2>&1 | grep -v warning | head -20; }
done
for src in $J/juce_graphics/*.c $J/juce_graphics/juce_graphics_Harfbuzz.cpp; do
  case "$src" in *avx2*|*sse41*) continue;; esac
  o=build/macg/juce_g_$(basename "$src" | sed "s/\.[a-z]*$//").o
  [ -f $o ] || { echo "compile $(basename $src)"; case "$src" in *.c) clang -O1 -w $D -I$J -Itools/mac_juce -c "$src" -o $o;; *) clang++ $F -w -c "$src" -o $o;; esac; }
done
[ -f build/macg/juce_core_ct.o ] || clang++ $F -c $J/juce_core/juce_core_CompilationTime.cpp -o build/macg/juce_core_ct.o
clang++ $F -O2 -w -Ijuce/app -Ijuce/linkfix -I$L/include -I$L/modules/asio-standalone/asio/include -DLINK_PLATFORM_MACOSX=1 ${EXTRA:-} -c tools/splash_still.cpp -o build/mac/splash_still.o
clang++ -o build/mac/splash_still build/mac/splash_still.o build/macg/juce_*.o -framework Foundation -framework AppKit -framework CoreAudio -framework AudioToolbox -framework CoreMIDI -framework Accelerate -framework IOKit -framework Security -framework SystemConfiguration -framework CoreImage -framework CoreText -framework CoreGraphics -framework QuartzCore -lz
build/mac/splash_still "${PRIV:-$PWD/private}/decker.ttf" "$OUT" "$@"
