#!/bin/sh
# KUAL "Stop inkterm": ask inkterm to quit (session.sh then restores the UI).
# If the UI still isn't restored a few seconds later, restore it directly.
D=/mnt/us/extensions/inkterm
killall inkterm 2>/dev/null
sleep 4
[ -e /var/tmp/inkterm-run/state/active ] && /bin/sh "$D/bin/restore.sh"
# clear a stale marker left by a session that died before restore (e.g. power loss)
rm -rf /var/tmp/inkterm-run/state
# older firmware: in case inkterm was started by hand with -p
killall -CONT cvm 2>/dev/null
exit 0
