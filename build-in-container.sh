#!/bin/sh
# Runs inside the Docker container. Builds FBInk + inkterm as static ARM binaries into ./out
set -eu
cd /work
CROSS=arm-linux-gnueabihf

# FBInk is pinned to a known-good commit so builds don't change when FBInk does.
# To upgrade, change FBINK_REF (and FBINK_LABEL), rebuild and test on the Kindle.
FBINK_REF=bab62e96716ef978dab52048eb4d1c79a8eecfa7
FBINK_LABEL=master-bab62e9   # newer than the v1.25.0 release

echo "== FBInk $FBINK_LABEL"
if [ ! -d FBInk/.git ]; then
	git init -q FBInk
	git -C FBInk remote add origin https://github.com/NiLuJe/FBInk.git
fi
if [ "$(git -C FBInk rev-parse HEAD 2>/dev/null)" != "$FBINK_REF" ]; then
	git -C FBInk fetch -q --depth 1 origin "$FBINK_REF"
	git -C FBInk checkout -q --detach "$FBINK_REF"
	git -C FBInk submodule update -q --init --recursive --depth 1
fi
make -C FBInk clean >/dev/null 2>&1 || true
# FBINK_VERSION given explicitly: the shallow checkout has no tags for 'git describe' to find
make -C FBInk CROSS_TC=$CROSS KINDLE=true FBINK_VERSION="$FBINK_LABEL" staticlib
[ -f FBInk/Release/libfbink.a ] || { echo "FBInk did not produce Release/libfbink.a"; exit 1; }

echo "== libvterm (Debian armhf package)"
VTERM_LIB=$(ls /usr/lib/arm-linux-gnueabihf/libvterm.a 2>/dev/null || true)
[ -n "$VTERM_LIB" ] || { echo "libvterm.a not found in the libvterm-dev:armhf package"; exit 1; }
# copy just the libvterm headers, so the host's own /usr/include doesn't leak into the ARM build
mkdir -p vterm/include
cp /usr/include/vterm.h /usr/include/vterm_keycodes.h vterm/include/

echo "== inkterm"
make -C inkterm clean
make -C inkterm CROSS=$CROSS- \
	FBINK_DIR=/work/FBInk FBINK_LIB=/work/FBInk/Release/libfbink.a \
	VTERM_DIR=/work/vterm VTERM_LIB="$VTERM_LIB" \
	LDFLAGS=-static

mkdir -p out
cp inkterm/inkterm inkterm/typewriter out/
${CROSS}-strip out/inkterm out/typewriter
cp out/inkterm kindle/extensions/inkterm/bin/
# typewriter is no longer shipped (the KUAL latency test uses inkterm); it stays in out/ as a dev tool
rm -f kindle/extensions/inkterm/bin/typewriter
echo "== done"
file out/*
