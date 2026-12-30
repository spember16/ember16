# [gpu612] sp16-app-hf:local - the hard-float toolchain of EMBER16's Linux 6.12 GPU build (SP16_ABI=hf).
# Mesa's open GPU stack (etnaviv) for the SP-16 is a hard-float glibc 2.39 build (~/code/third_party/nk-gfx,
# Ubuntu 24.04 armhf). A process has one float ABI and one glibc, so the 6.12 app that loads it is built the same way:
# arm-linux-gnueabihf gcc 13 against the very libc6:armhf (2.39-0ubuntu8.13) the Mesa package ships.
# Base: nk-gfx:local (Ubuntu 24.04, armhf multiarch, g++-arm-linux-gnueabihf, qemu-user). Added: the armhf ALSA and
# X11 headers JUCE 9 compiles against (JUCE loads libX11 at run time only; 6.12 never does), cmake for FreeType.
# build: docker build -t sp16-app-hf:local -f tools/docker/sp16-app-hf.Dockerfile tools/docker
FROM nk-gfx:local
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
 && apt-get install -y --no-install-recommends cmake \
      libasound2-dev:armhf libx11-dev:armhf libxext-dev:armhf libxrandr-dev:armhf libxrender-dev:armhf libxcomposite-dev:armhf \
 && rm -rf /var/lib/apt/lists/*
