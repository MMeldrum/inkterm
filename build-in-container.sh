#!/bin/sh
# Runs inside the Docker container. Builds FBInk + inkterm as static ARM binaries into ./out
set -eu
cd /work
CROSS=arm-linux-gnueabihf

echo "== FBInk"
if [ ! -d FBInk ]; then
	git clone --depth 1 --recurse-submodules --shallow-submodules https://github.com/NiLuJe/FBInk.git
fi
make -C FBInk clean >/dev/null 2>&1 || true
make -C FBInk CROSS_TC=$CROSS KINDLE=true staticlib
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
cp out/inkterm out/typewriter kindle/extensions/inkterm/bin/ 2>/dev/null || true
${CROSS}-strip out/inkterm out/typewriter
echo "== done"
file out/*
