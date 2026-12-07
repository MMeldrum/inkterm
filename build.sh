#!/bin/sh
# Run this on your computer (macOS or Linux, with Docker):  sh build.sh
# Results: out/inkterm and out/typewriter (copy them to the Kindle, e.g. /mnt/us/inkterm/)
set -eu
cd "$(dirname "$0")"
docker build -t inkterm-builder .
docker run --rm -v "$PWD":/work inkterm-builder sh /work/build-in-container.sh 2>&1 | tee build.log
