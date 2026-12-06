#!/bin/sh
# One inkterm session: take the screen from the Kindle UI, run inkterm, give the screen back.
#   session.sh ROTATION SIZE MODE        (see start.sh)
# Modes, based on KOReader's Kindle launcher (platform/kindle/koreader.sh):
#   freeze  pause + SIGSTOP the Java framework (cvm), so nothing can draw; resuming is instant.
#           (KOReader only does the cvm part on older firmware; here it's used on all.)
#   stop    'stop lab126_gui' (KOReader's --framework_stop); reliable, but restarting the UI
#           on exit can take a minute or more
#   pause   hide the status bar (pillow), stop the statusbar job, SIGSTOP the window manager
#
# On the Kindle /tmp and /var/tmp are the same folder, so everything we keep at runtime
# lives in one folder, $RUN: the inkterm binary copy, and the session markers in $RUN/state.
D=/mnt/us/extensions/inkterm
RUN=/var/tmp/inkterm-run
STATE=$RUN/state
ROT="${1:-1}"
SIZE="${2:-2}"
MODE="${3:-freeze}"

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
echo "session.sh: $("$RUN/inkterm" -V), rotation $ROT, size $SIZE, mode $MODE"

# Let KUAL close before we take over.
sleep 1

if [ "$MODE" = stop ]; then
	# Stopping the framework signals the processes it started; don't let that take us down.
	trap "" TERM HUP
	if stop lab126_gui >/dev/null 2>&1; then
		: >"$STATE/framework"
		echo "session.sh: Kindle framework stopped"
		# give the teardown time to finish (KOReader waits 1.25 s)
		sleep 2
	else
		echo "session.sh: couldn't stop the framework, freezing it instead"
		MODE=freeze
	fi
	trap - TERM HUP
fi

if [ "$MODE" = pause ] || [ "$MODE" = freeze ]; then
	# Save the screen so it can be put back exactly on exit.
	cat /dev/fb0 >"$STATE/fb.dump" 2>/dev/null
	if lipc-set-prop com.lab126.pillow disableEnablePillow disable 2>/dev/null; then
		: >"$STATE/pillow"
	fi
	# the status bar's separate job, where the firmware has one (KOReader verified this on 5.17-5.19)
	if [ -f /etc/upstart/statusbar.conf ] && stop statusbar >/dev/null 2>&1; then
		: >"$STATE/statusbar"
	fi
	if killall -STOP awesome 2>/dev/null; then
		: >"$STATE/awesome"
	fi
fi
if [ "$MODE" = freeze ]; then
	# the Java framework draws the home screen (e.g. covers loading later); freeze it too
	if killall -STOP cvm 2>/dev/null; then
		: >"$STATE/cvm"
		echo "session.sh: Kindle framework (cvm) frozen"
	else
		echo "session.sh: no cvm process to freeze"
	fi
fi

cd /mnt/us
"$RUN/inkterm" -k auto -r "$ROT" -s "$SIZE"
echo "session.sh: inkterm exited with status $?"

/bin/sh "$D/bin/restore.sh"
