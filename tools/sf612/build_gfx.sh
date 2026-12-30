#!/bin/sh
# [softfp612] Mesa 26.2.8 (etnaviv) + libdrm + the runtime libraries for the softfp 6.12 app: the same pinned sources,
# patches and options as the hard-float package (~/code/third_party/nk-gfx, read-only here), built by sp16-app-sf612:local.
# usage: tools/sf612/build_gfx.sh   -> build/sf612/gfx/ (lib/, bin/gfx-info, LICENSES/, VERSIONS.txt)
set -e
cd "$(dirname "$0")/../.."
NK=${NK:-$HOME/code/third_party/nk-gfx}
mkdir -p build/sf612/gfx
docker run --rm -v sp16-sf612-gfx:/w -v nk-gfx-work:/nk:ro -v "$NK":/src:ro -v "$PWD":/r sp16-app-sf612:local bash -c '
set -euo pipefail
eval "$(grep -E "^(MESA_VER|MESA_SHA|DRM_VER|DRM_SHA)=" /src/scripts/build-in-container.sh)"
W=/w; SRC=$W/src BLD=$W/build STAGE=$W/stage SR=/opt/sf612/sysroot; rm -rf $SRC $BLD $STAGE; mkdir -p $SRC $BLD $STAGE
echo "$DRM_SHA  /nk/dl/libdrm-$DRM_VER.tar.xz" | sha256sum -c -; echo "$MESA_SHA  /nk/dl/mesa-$MESA_VER.tar.xz" | sha256sum -c -
tar -C $SRC -xf /nk/dl/libdrm-$DRM_VER.tar.xz; tar -C $SRC -xf /nk/dl/mesa-$MESA_VER.tar.xz
for p in /src/patches/*.patch; do echo "patch: $(basename $p)"; patch -d $SRC/mesa-$MESA_VER -p1 --no-backup-if-mismatch < $p; done
mkdir -p $W/pc; sed "s#^prefix=.*#prefix=$SR/usr#" $SR/usr/lib/pkgconfig/zlib.pc > $W/pc/zlib.pc
export PKG_CONFIG_LIBDIR=$STAGE/usr/lib/pkgconfig:$W/pc:/usr/share/pkgconfig
fix_pc() { sed -i "s#^prefix=/usr\$#prefix=$STAGE/usr#" $STAGE/usr/lib/pkgconfig/*.pc; }
C="--cross-file /r/tools/sf612/cross.ini --prefix /usr --libdir lib -Doptimization=2 -Ddebug=false -Db_ndebug=true -Dstrip=true --wrap-mode nofallback"
echo "=== libdrm"; meson setup $BLD/libdrm $SRC/libdrm-$DRM_VER $C -Detnaviv=enabled -Dintel=disabled -Dradeon=disabled -Damdgpu=disabled -Dnouveau=disabled -Dvmwgfx=disabled -Domap=disabled -Dexynos=disabled -Dfreedreno=disabled -Dtegra=disabled -Dvc4=disabled -Dcairo-tests=disabled -Dvalgrind=disabled -Dman-pages=disabled -Dtests=false > $BLD/libdrm.log || { tail -n 40 $BLD/libdrm.log; exit 1; }
ninja -C $BLD/libdrm >> $BLD/libdrm.log; DESTDIR=$STAGE ninja -C $BLD/libdrm install >> $BLD/libdrm.log; fix_pc
echo "=== mesa"; meson setup $BLD/mesa $SRC/mesa-$MESA_VER $C -Dgallium-drivers=etnaviv -Dvulkan-drivers= -Dplatforms= -Dglx=disabled -Degl=enabled -Dgbm=enabled -Dgles1=disabled -Dgles2=enabled -Dopengl=false -Dglvnd=disabled -Dllvm=disabled -Dgallium-va=disabled -Dgallium-rusticl=false -Dteflon=false -Dspirv-tools=disabled -Dzstd=disabled -Dlibunwind=disabled -Dvalgrind=disabled -Dlmsensors=disabled -Dxmlconfig=disabled -Dexpat=disabled -Dperfetto=false -Dsysprof=false -Dhtml-docs=disabled -Dvideo-codecs= > $BLD/mesa.log || { tail -n 40 $BLD/mesa.log; exit 1; }
ninja -C $BLD/mesa -j10 >> $BLD/mesa.log || { grep -n "error" $BLD/mesa.log | head; tail -n 40 $BLD/mesa.log; exit 1; }
DESTDIR=$STAGE ninja -C $BLD/mesa install >> $BLD/mesa.log; fix_pc
G=/r/build/sf612/gfx; rm -rf $G; mkdir -p $G/lib/gbm $G/bin $G/LICENSES
arm-linux-gnueabi-gcc -O2 -s -Wl,-rpath-link,$STAGE/usr/lib:/opt/sf612/arm-linux-gnueabi/lib -o $G/bin/gfx-info /src/gfx-info/gfx-info.c $(pkg-config --cflags --libs libdrm gbm egl glesv2)
cp $STAGE/usr/lib/gbm/dri_gbm.so $G/lib/gbm/
find_so() { for d in $STAGE/usr/lib $SR/lib $SR/usr/lib /opt/sf612/arm-linux-gnueabi/lib; do [ -e $d/$1 ] && { readlink -f $d/$1; return; }; done; echo "UNRESOLVED $1" >&2; return 1; }
Q="ld-linux.so.3 libc.so.6 libm.so.6 libgcc_s.so.1 libasound.so.2 libEGL.so.1 libGLESv2.so.2 libgbm.so.1 $(arm-linux-gnueabi-readelf -d $G/lib/gbm/dri_gbm.so | sed -n "s/.*NEEDED.*\[\(.*\)\]/\1/p")"
while [ -n "$Q" ]; do set -- $Q; n=$1; shift; Q="$*"; [ -f $G/lib/$n ] && continue; cp $(find_so $n) $G/lib/$n; Q="$Q $(arm-linux-gnueabi-readelf -d $G/lib/$n | sed -n "s/.*NEEDED.*\[\(.*\)\]/\1/p" | tr "\n" " ")"; done
for f in $G/lib/*.so* $G/lib/gbm/*.so; do case $f in */ld-linux*|*/libc.so.6) arm-linux-gnueabi-strip --strip-debug $f;; *) arm-linux-gnueabi-strip --strip-unneeded $f;; esac; done
chmod 0755 $G/lib/ld-linux.so.3 $G/bin/*
M=$SRC/mesa-$MESA_VER
cp $M/docs/license.rst $G/LICENSES/mesa-license.rst; cp -r $M/licenses $G/LICENSES/mesa-spdx; sed -n 1,25p $SRC/libdrm-*/xf86drm.c > $G/LICENSES/libdrm-header.txt; sed -n 1,25p $SRC/libdrm-*/etnaviv/etnaviv_device.c > $G/LICENSES/libdrm-etnaviv-header.txt
cp /usr/share/doc/libc6/copyright $G/LICENSES/glibc-copyright; cp /usr/share/common-licenses/LGPL-2.1 /usr/share/common-licenses/GPL-3 $G/LICENSES/; cp /usr/share/doc/libstdc++6/copyright $G/LICENSES/libstdc++-gcc-copyright; cp /usr/share/doc/zlib1g/copyright $G/LICENSES/zlib-copyright; cp /opt/sf612/LICENSES/*.dsc $G/LICENSES/ 2>/dev/null || true
v() { basename /opt/sf612/LICENSES/$1_*.dsc .dsc; }
{ echo "softfp runtime for EMBER16 on Linux 6.12: armv7-a NEON, softfp calling convention, gcc $(arm-linux-gnueabi-gcc -dumpfullversion)"; echo "Mesa $MESA_VER etnaviv + patches/$(ls /src/patches | tr "\n" " ")"; echo "libdrm $DRM_VER"; echo "$(v glibc) (Ubuntu source, built here)"; echo "$(v zlib)"; echo "$(v alsa-lib)"; echo "libstdc++ / libgcc_s: GCC 13.3.0 (ftp.gnu.org), built here"; } > $G/VERSIONS.txt
mkdir -p $G/share/alsa; cp -L $SR/usr/share/alsa/alsa.conf $G/share/alsa/
for f in $G/lib/*.so* $G/lib/gbm/*.so $G/bin/*; do arm-linux-gnueabi-readelf -h $f | grep -q "hard-float" && { echo "HARD-FLOAT: $f"; exit 1; }; arm-linux-gnueabi-readelf -A $f | grep -q "VFP_args: VFP" && { echo "VFP args: $f"; exit 1; }; done; ls -la $G/lib; cat $G/VERSIONS.txt'
