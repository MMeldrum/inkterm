#!/bin/sh
# typewriter reads keys from a terminal, so it's best run over SSH; from KUAL this just checks the screen works.
D=/mnt/us/extensions/inkterm
cp "$D/bin/typewriter" /tmp/typewriter && chmod +x /tmp/typewriter
/tmp/typewriter </dev/null >"$D/typewriter.log" 2>&1
