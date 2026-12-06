#!/bin/sh
# One inkterm session: take the screen from the Kindle UI, run inkterm, give the screen back.
# Approach follows KOReader's Kindle launcher (platform/kindle/koreader.sh) for FW >= 5.7.2.
#
# Note: on the Kindle /tmp and /var/tmp are the same place, so everything we keep at runtime
# lives in one folder, $RUN: the inkterm binary copy, and the session markers in $RUN/state.
D=/mnt/us/extensions/inkterm
RUN=/var/tmp/inkterm-run
STATE=$RUN/state
SIZE="${1:-2}"

# 0.1.0/0.2.0 left a copy of the binary at /var/tmp/inkterm (= /tmp/inkterm); remove it if it's a file.
[ -f /var/tmp/inkterm ] && rm -f /var/tmp/inkterm

if [ -e "$STATE/active" ]; then
	echo "session.sh: a session is already running (if not, use KUAL > inkterm > Stop to reset)"
	exit 1
fi
if ! mkdir -p "$STATE" || ! : >"$STATE/active"; then
	echo "session.sh: could not create $STATE, not starting"
	exit 1
fi

# inkterm reads the keyboard itself; copy it out of the USB area in case that doesn't allow executing.
if ! cp "$D/bin/inkterm" "$RUN/inkterm" || ! chmod +x "$RUN/inkterm"; then
	echo "session.sh: could not copy inkterm to $RUN, not starting"
	rm -rf "$STATE"
	exit 1
fi
echo "session.sh: $("$RUN/inkterm" -V)"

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

cd /mnt/us
"$RUN/inkterm" -k auto -s "$SIZE"
echo "session.sh: inkterm exited with status $?"

/bin/sh "$D/bin/restore.sh"
