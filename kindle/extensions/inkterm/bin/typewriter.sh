#!/bin/sh
# typewriter reads keys from a terminal, so it's best run over SSH; from KUAL this just checks the screen works.
D=/mnt/us/extensions/inkterm
mkdir -p /var/tmp/inkterm-run && cp "$D/bin/typewriter" /var/tmp/inkterm-run/typewriter && chmod +x /var/tmp/inkterm-run/typewriter
/var/tmp/inkterm-run/typewriter </dev/null >"$D/typewriter.log" 2>&1
