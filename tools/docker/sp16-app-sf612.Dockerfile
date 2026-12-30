# [softfp612] sp16-app-sf612:local - the SOFTFP toolchain + runtime for EMBER16 on Linux 6.12 (SP16_ABI=sf612).
# Why: the SP-16 plug-in format (sp16plugins SPEC) is ARM EABI5 softfp. A process has one float ABI, so the hard-float
# 6.12 build (sp16-app-hf) can never load those plug-ins. This image makes the same userland (glibc 2.39 of Ubuntu 24.04,
# GCC 13.3 runtime, zlib, alsa-lib) with the softfp calling convention: float arguments travel in core registers, every
# calculation still uses VFP / NEON (-mfpu=neon). Ubuntu's own armel packages are ARMv5 soft-float, too slow: not used.
# Sources: Ubuntu's (apt, signed) for glibc / zlib / alsa-lib = the versions the hard-float build ships; GCC from
# ftp.gnu.org with its signature checked. Default mode Thumb-2, as Ubuntu's armhf compiler, so the two builds compare.
# build: docker build -t sp16-app-sf612:local -f tools/docker/sp16-app-sf612.Dockerfile tools/docker
FROM nk-gfx:local AS src
ENV DEBIAN_FRONTEND=noninteractive
RUN sed -i 's/^Types: deb$/Types: deb deb-src/' /etc/apt/sources.list.d/ubuntu.sources && apt-get update \
 && apt-get install -y --no-install-recommends dpkg-dev quilt wget gpg gpgv gawk texinfo autoconf automake libtool cmake \
      libgmp-dev libmpfr-dev libmpc-dev build-essential patch bison flex gcc-arm-linux-gnueabi libc6-dev-armel-cross linux-libc-dev-armel-cross \
 && mkdir -p /src && cd /src && apt-get source glibc zlib alsa-lib && rm -rf glibc-*/.pc && ls /src
RUN cd /src && wget -q https://ftp.gnu.org/gnu/gcc/gcc-13.3.0/gcc-13.3.0.tar.xz https://ftp.gnu.org/gnu/gcc/gcc-13.3.0/gcc-13.3.0.tar.xz.sig https://ftp.gnu.org/gnu/gnu-keyring.gpg \
 && gpgv --keyring ./gnu-keyring.gpg gcc-13.3.0.tar.xz.sig gcc-13.3.0.tar.xz && tar xf gcc-13.3.0.tar.xz && rm gcc-13.3.0.tar.xz

FROM src AS build
ENV P=/opt/sf612 S=/opt/sf612/sysroot AF="-march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=softfp"
RUN mkdir -p $S/usr/include && cd /usr/arm-linux-gnueabi/include && cp -a linux asm asm-generic $S/usr/include/ \
 && for d in drm misc mtd rdma scsi sound video xen; do [ -d $d ] && cp -a $d $S/usr/include/; done; test -f $S/usr/include/linux/futex.h
# glibc, first compiler = Ubuntu's armel cross gcc 13.3 (its libgcc is only linked, never shipped)
RUN mkdir -p /b/glibc && cd /b/glibc && /src/glibc-2.39/configure --prefix=/usr --host=arm-linux-gnueabi --build=$(gcc -dumpmachine) \
      --with-headers=$S/usr/include --enable-kernel=4.19 --disable-werror --enable-stack-protector=strong --disable-profile --disable-nscd \
      --enable-bind-now libc_cv_slibdir=/lib libc_cv_rtlddir=/lib \
      CC="arm-linux-gnueabi-gcc -U_TIME_BITS -U_FILE_OFFSET_BITS -U_FORTIFY_SOURCE $AF" CXX=/bin/false CFLAGS="-O2 -g0" > configure.log 2>&1 \
 && grep -E "sysdeps dirs|^config-sysdirs" config.make | tr ' ' '\n' | grep -E "arm" | head \
 && make -j12 > make.log 2>&1 && make install DESTDIR=$S > install.log 2>&1 \
 || (for f in configure.log make.log install.log; do echo == $f; tail -n 40 $f; done; false)
RUN mkdir -p /b/gcc && cd /b/gcc && /src/gcc-13.3.0/configure --target=arm-linux-gnueabi --prefix=$P --with-sysroot=$S \
      --enable-languages=c,c++ --disable-multilib --disable-nls --disable-bootstrap --disable-libsanitizer --disable-libgomp \
      --disable-libquadmath --disable-libssp --disable-libitm --disable-libvtv --disable-libcc1 --with-arch=armv7-a --with-tune=cortex-a9 \
      --with-fpu=neon --with-float=softfp --with-mode=thumb --enable-threads=posix --enable-__cxa_atexit --with-gcc-major-version-only \
      --with-as=/usr/bin/arm-linux-gnueabi-as --with-ld=/usr/bin/arm-linux-gnueabi-ld > configure.log 2>&1 \
 && make -j12 all-gcc all-target-libgcc all-target-libstdc++-v3 > make.log 2>&1 \
 && make install-strip-gcc install-target-libgcc install-target-libstdc++-v3 > install.log 2>&1 \
 || (grep -n -iE "error" configure.log make.log | tail -n 20; tail -n 30 make.log; false)
RUN for t in ar as ld nm objcopy objdump ranlib readelf strip strings; do ln -sf /usr/bin/arm-linux-gnueabi-$t $P/bin/arm-linux-gnueabi-$t; done
ENV PATH=/opt/sf612/bin:$PATH
RUN cd /src/zlib-* && CHOST=arm-linux-gnueabi CFLAGS="-O2 $AF -fPIC" ./configure --prefix=/usr > /dev/null && make -j8 > /dev/null && make install DESTDIR=$S > /dev/null \
 && cd /src/alsa-lib-* && ([ -x configure ] || autoreconf -fi > /dev/null 2>&1) \
 && ./configure --host=arm-linux-gnueabi --prefix=/usr --disable-python --disable-static --with-plugindir=/usr/lib/alsa-lib --with-configdir=/usr/share/alsa CFLAGS="-O2 $AF" > /tmp/alsa.log 2>&1 \
 && make -j12 >> /tmp/alsa.log 2>&1 && make install DESTDIR=$S >> /tmp/alsa.log 2>&1 || (tail -n 40 /tmp/alsa.log; false)
RUN cp -a /usr/include/X11 $S/usr/include/ 2>/dev/null; ls $S/lib $S/usr/lib | head -80; dpkg-query -W libc6:armhf; (cd /src && ls -d *-*/)

FROM nk-gfx:local
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends cmake libx11-dev:armhf libxext-dev:armhf libxrandr-dev:armhf libxrender-dev:armhf libxcomposite-dev:armhf \
      libgmp10 libmpfr6 libmpc3 && rm -rf /var/lib/apt/lists/*
COPY --from=build /opt/sf612 /opt/sf612
RUN mkdir -p /opt/sf612/LICENSES && cp -a /usr/include/X11 /opt/sf612/sysroot/usr/include/
COPY --from=src /src/*.dsc /opt/sf612/LICENSES/
ENV PATH=/opt/sf612/bin:$PATH
