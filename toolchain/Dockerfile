# sp16-app toolchain: GCC 12 (Debian bookworm, arm-linux-gnueabi) + a Debian 7 "wheezy" armel sysroot (eglibc 2.13,
# the SP-16's glibc) built with debootstrap from archive.debian.org. Link libstdc++/libgcc statically.
FROM debian:bookworm
RUN apt-get update && apt-get install -y --no-install-recommends \
      g++-arm-linux-gnueabi cmake ninja-build make debootstrap debian-archive-keyring ca-certificates pkg-config \
      binutils-arm-linux-gnueabi python3 && rm -rf /var/lib/apt/lists/*
# Signatures stay checked: wheezy's archive key lives in the removed-keys keyring.
RUN debootstrap --foreign --arch=armel --variant=minbase \
      --keyring=/usr/share/keyrings/debian-archive-removed-keys.gpg \
      --include=libc6-dev,linux-libc-dev,libasound2-dev,libx11-dev,libxext-dev,libxrandr-dev,libxrender-dev,libxcomposite-dev,libxcursor-dev,libxinerama-dev,libxi-dev,libfreetype6-dev,libgles2-mesa-dev,libegl1-mesa-dev,zlib1g-dev \
      wheezy /sysroot http://archive.debian.org/debian \
 && cd /sysroot && for d in var/cache/apt/archives; do for p in $d/*.deb; do dpkg-deb -x "$p" /sysroot; done; done \
 && rm -rf /sysroot/var/cache/apt/archives/*.deb
# Use ONLY the wheezy sysroot: drop bookworm's armel glibc (headers, crt, libs) that the cross gcc would search first.
RUN dpkg -r --force-depends libc6-dev-armel-cross linux-libc-dev-armel-cross libc6-armel-cross 2>&1 | tail -2; \
    ls /usr/arm-linux-gnueabi/lib | head; true
