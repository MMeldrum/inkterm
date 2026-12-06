#!/bin/sh
# KUAL entry point. Starts an inkterm session in the background and returns at once,
# so KUAL can close. Usage: start.sh [-s SCALE]
D=/mnt/us/extensions/inkterm
SIZE=2
[ "${1:-}" = "-s" ] && SIZE="${2:-2}"
nohup /bin/sh "$D/bin/session.sh" "$SIZE" >"$D/inkterm.log" 2>&1 &
