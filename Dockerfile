# Build environment for inkterm: a Debian cross-compiler for 32-bit ARM hard-float
# (what the Kindle runs), plus Debian's armhf build of libvterm.
# amd64 image on purpose: Debian's cross-toolchains are reliably built for amd64 hosts;
# Docker Desktop on Apple Silicon runs it under emulation.
FROM --platform=linux/amd64 debian:trixie
RUN dpkg --add-architecture armhf \
 && apt-get update \
 && apt-get install -y --no-install-recommends \
      gcc-arm-linux-gnueabihf libc6-dev-armhf-cross make git ca-certificates file \
      libvterm-dev:armhf \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /work
