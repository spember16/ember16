#!/bin/sh
# Cross-build the JUCE 9 app (HOME) for the SP-16 (armv7-a, softfp, eglibc 2.13 sysroot, static libstdc++/libgcc).
set -e
cd "$(dirname "$0")/.."
# [djs-test] SP16_UNIT=sp16 (default: this build, unchanged) or djs1000 (the DJS-1000 smoke-test build, docs/DJS_TEST.md):
# -DSP16_UNIT_DJS1000=1, its own objects (djs_*.o) and its own binary build/ember16-djs1000. Stock kernel only.
SP16_UNIT=${SP16_UNIT:-sp16}
case "$SP16_UNIT" in
  sp16) OBJ=app; OUTBIN=sp16-juce-app ;;
  djs1000)
    [ "${SP16_PLAT:-stock}" = stock ] || { echo "SP16_UNIT=djs1000 needs SP16_PLAT=stock (no 6.12 path for the DJS-1000)"; exit 1; }
    OBJ=djs; OUTBIN=ember16-djs1000; EXTRA_DEFS="${EXTRA_DEFS:-} -DSP16_UNIT_DJS1000=1" ;;
  *) echo "SP16_UNIT must be sp16 or djs1000, not: $SP16_UNIT"; exit 1 ;;
esac
./tools/gen_registry.sh                     # [fxapps] one-file FX / app include lists
mkdir -p build && python3 -I tools/gen_appinfo.py build/appinfo.c "1.1.1+$(git rev-parse --short HEAD 2>/dev/null || echo dev)"   # [bootmenu]
docker run --rm -e EXTRA_DEFS="${EXTRA_DEFS:-}" -e OBJ="$OBJ" -e OUTBIN="$OUTBIN" -v "$PWD":/w -v "$HOME/code/juce-9/modules":/juce:ro -v "$HOME/code/freetype-2.13.3":/ftsrc:ro -v "$HOME/code/ableton-link":/link:ro sp16-app-tc:native sh -c '
set -e
CXX=arm-linux-gnueabi-g++
# FreeType 2.13.3, static, nothing optional (the unit FreeType is too old for JUCE 9)
if [ ! -f /w/build/ft/lib/libfreetype.a ]; then
  mkdir -p /w/build/ft-build && cd /w/build/ft-build
  cmake -G Ninja /ftsrc -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=arm -DCMAKE_C_COMPILER=arm-linux-gnueabi-gcc \
    -DCMAKE_C_FLAGS="-march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=softfp -fPIC -O2" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DCMAKE_INSTALL_PREFIX=/w/build/ft \
    -DFT_DISABLE_ZLIB=ON -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_PNG=ON -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON > /dev/null
  ninja > /dev/null && ninja install > /dev/null
fi
F="-march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=softfp -O2 -std=c++17 -fPIC -ffunction-sections -fdata-sections \
   -I/juce -I/w/juce/linkfix -I/link/include -I/link/modules/asio-standalone/asio/include -DLINK_PLATFORM_LINUX=1 -I/w/juce/spike -I/w/src -I/w/build/ft/include/freetype2 \
   -DNDEBUG=1 -DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 -DJUCE_STANDALONE_APPLICATION=1 \
   -DJUCE_USE_CURL=0 -DJUCE_WEB_BROWSER=0 -DJUCE_USE_XCURSOR=0 -DJUCE_USE_XINERAMA=0 -DJUCE_USE_XINPUT=0 \
   -DJUCE_USE_FONTCONFIG=0 -DJUCE_JACK=0 -DJUCE_USE_XSHM=1 -DJUCE_USE_XRANDR=1 -DJUCE_USE_XRENDER=1 \
   -DJUCE_MODULE_AVAILABLE_juce_core=1 -DJUCE_MODULE_AVAILABLE_juce_events=1 -DJUCE_MODULE_AVAILABLE_juce_graphics=1 \
   -DJUCE_MODULE_AVAILABLE_juce_gui_basics=1 -DJUCE_MODULE_AVAILABLE_juce_data_structures=1 -DJUCE_MODULE_AVAILABLE_juce_audio_basics=1 -DJUCE_MODULE_AVAILABLE_juce_audio_formats=1 -DJUCE_USE_MP3AUDIOFORMAT=1 -DJUCE_USE_FLAC=1 -DJUCE_USE_OGGVORBIS=0 -DJUCE_USE_OPUS=0 -DJUCE_USE_LAME_AUDIO_FORMAT=0 -DJUCE_USE_WINDOWS_MEDIA_FORMAT=0"
mkdir -p /w/build/juce && cd /w/build/juce
# [integrate] the objects below are reused while newer than their source: a change of $F (e.g. JUCE_USE_FLAC 0 -> 1)
# must rebuild them, or the old objects link silently without it
echo "$F" > /tmp/juce_flags.txt
if ! cmp -s /tmp/juce_flags.txt flags.txt; then echo "JUCE flags changed: rebuilding the JUCE objects"; rm -f juce_*.o; cp /tmp/juce_flags.txt flags.txt; fi
CC=arm-linux-gnueabi-gcc
FC=$(echo "$F" | sed "s/-std=c++17/-std=gnu11/")
for m in juce_core juce_events juce_data_structures juce_graphics juce_gui_basics juce_audio_basics juce_audio_formats; do
  for src in /juce/$m/*.cpp /juce/$m/*.c; do
    [ -f "$src" ] || continue
    case "$src" in *avx2*|*sse41*|*ogg*|*opus*) continue;; esac      # [integrate] FLAC + MP3 read (flac_1/2.c compiled), no Ogg / Opus
    o=$(basename "$src" | sed "s/\.[a-z]*$/.o/")
    [ -f "$o" -a "$o" -nt "$src" ] && continue
    echo "compile $(basename $src)"
    case "$src" in *.c) $CC $FC -c "$src" -o "$o";; *) $CXX $F -c "$src" -o "$o";; esac
  done
done
# [emureels] emux (emulator screen copy), [abcapture] abtap (A/B capture tap), [system] touchcal, [sampling] sampling, [trackmenu] trackmenu mixer tracksetting, [sequencer] tmseq, [project] project browse, [midi] midi_out, [voice] voicepage, [fxframe] fxpage, [fxanim] fxanim, [tracktypes] miditrack, [song] arranger songpages, [pretest] threads frametime, [gpu] gles gpufb text (GPU GRAPHICS), [chop] chop
for c in skin png home utility project browse panel audio threads frametime midi_in midi_out trackmenu fxanim mixer tracksetting tmseq voicepage fxpage pbdetail touchcal sampling miditrack arranger songpages gles gpufb text wavelook chop abtap emux; do $CC $FC $EXTRA_DEFS -std=gnu99 -Wall -c /w/src/$c.c -o ${OBJ}_$c.o; done
$CC $FC -c /w/build/appinfo.c -o ${OBJ}_appinfo.o                       # [bootmenu] the boot menu app-info note
$CXX $F $EXTRA_DEFS -Wall -c /w/juce/app/Main.cpp -o ${OBJ}_main.o
$CXX -march=armv7-a -mfloat-abi=softfp -o /w/build/$OUTBIN ${OBJ}_*.o juce_*.o \
   -static-libstdc++ -static-libgcc -Wl,--wrap=dlsym -Wl,--gc-sections -Wl,--as-needed /w/build/ft/lib/libfreetype.a /sysroot/usr/lib/arm-linux-gnueabi/libz.a -lasound -lpthread -ldl -lrt -lm
cp /w/build/$OUTBIN /w/build/$OUTBIN.sym; arm-linux-gnueabi-strip /w/build/$OUTBIN
echo "--- glibc versions used:"; arm-linux-gnueabi-objdump -T /w/build/$OUTBIN | grep -o "GLIBC_[0-9.]*" | sort -u -V | tr "\n" " "; echo
echo "--- GLIBCXX imports: $(arm-linux-gnueabi-objdump -T /w/build/$OUTBIN | grep -c GLIBCXX || true)"
echo "--- NEEDED:"; arm-linux-gnueabi-readelf -d /w/build/$OUTBIN | grep NEEDED
ls -la /w/build/$OUTBIN
'

# gate: nothing newer than the unit's glibc 2.13, no shared libstdc++
docker run --rm -v "$PWD":/w sp16-app-tc:native sh -c "arm-linux-gnueabi-objdump -T /w/build/$OUTBIN" > build/.syms
if grep -qE "GLIBC_2\.(1[4-9]|[2-9][0-9])|GLIBCXX" build/.syms; then echo "GATE FAILED: symbols newer than the unit"; exit 1; fi
python3 -I tools/check_appinfo.py build/$OUTBIN || { echo "GATE FAILED: boot menu app-info note"; exit 1; }   # [bootmenu]
echo "gate ok"
