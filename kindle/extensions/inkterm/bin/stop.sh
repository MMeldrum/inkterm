#!/bin/sh
# KUAL "Stop inkterm": ask inkterm to quit (session.sh then restores the UI).
# If the UI still isn't restored a few seconds later, restore it directly.
D=/mnt/us/extensions/inkterm
killall inkterm 2>/dev/null
sleep 4
[ -e /var/tmp/inkterm/active ] && /bin/sh "$D/bin/restore.sh"
# older firmware: in case inkterm was started by hand with -p
killall -CONT cvm 2>/dev/null
exit 0
