#!/bin/sh
# One inkterm session: take the screen from the Kindle UI, run inkterm, give the screen back.
# Approach follows KOReader's Kindle launcher (platform/kindle/koreader.sh) for FW >= 5.7.2.
D=/mnt/us/extensions/inkterm
STATE=/var/tmp/inkterm
SIZE="${1:-2}"

if [ -e "$STATE/active" ]; then
	echo "session.sh: a session is already running"
	exit 1
fi
mkdir -p "$STATE"
: >"$STATE/active"

# Let KUAL close and the home screen finish redrawing before we take over,
# so nothing gets painted on top of the terminal afterwards.
sleep 1

# Save the screen so it can be put back exactly on exit.
cat /dev/fb0 >"$STATE/fb.dump" 2>/dev/null

# Hide the status bar ("pillow") ...
if lipc-set-prop com.lab126.pillow disableEnablePillow disable 2>/dev/null; then
	: >"$STATE/pillow"
fi
# ... and stop its separate job, where the firmware has one (KOReader verified this on 5.17-5.19).
if [ -f /etc/upstart/statusbar.conf ] && stop statusbar >/dev/null 2>&1; then
	: >"$STATE/statusbar"
fi
# Pause the window manager, so the clock and other UI updates can't draw over the terminal.
if killall -STOP awesome 2>/dev/null; then
	: >"$STATE/awesome"
fi

# inkterm reads the keyboard itself; copy it to /tmp in case the USB area doesn't allow executing.
cp "$D/bin/inkterm" /tmp/inkterm && chmod +x /tmp/inkterm
cd /mnt/us
/tmp/inkterm -k auto -s "$SIZE"
echo "inkterm exited with status $?"

/bin/sh "$D/bin/restore.sh"
