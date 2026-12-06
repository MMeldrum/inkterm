#!/bin/sh
# Give the screen back to the Kindle UI. Safe to run more than once: it only undoes
# what session.sh recorded in $STATE.
RUN=/var/tmp/inkterm-run
STATE=$RUN/state
[ -e "$STATE/active" ] || exit 0

# Let the Kindle sleep again (previous screensaver setting).
if [ -e "$STATE/awake" ]; then
	lipc-set-prop com.lab126.powerd preventScreenSaver "$(cat "$STATE/awake")" 2>/dev/null
fi

if [ -e "$STATE/framework" ]; then
	rm -rf "$STATE"
	# Restarting the framework is a full restart of the Kindle UI and can take a minute or more,
	# with nothing on screen meanwhile; say so.
	[ -x "$RUN/inkterm" ] && "$RUN/inkterm" -M "Restarting the Kindle UI... this can take a minute"
	cd /
	start lab126_gui >/dev/null 2>&1
	echo "restore.sh: 'start lab126_gui' returned $?: $(status lab126_gui 2>&1)"
	# Wait for it to be running; retry once if it isn't after a minute.
	for attempt in 1 2; do
		i=0
		while [ $i -lt 60 ]; do
			status lab126_gui 2>/dev/null | grep -q "start/running" && break
			sleep 1
			i=$((i + 1))
		done
		if status lab126_gui 2>/dev/null | grep -q "start/running"; then
			echo "restore.sh: Kindle framework running after ${i}s (attempt $attempt)"
			exit 0
		fi
		echo "restore.sh: framework not running after 60s: $(status lab126_gui 2>&1)"
		[ $attempt = 1 ] && { start lab126_gui >/dev/null 2>&1; echo "restore.sh: retried start, returned $?"; }
	done
	echo "restore.sh: giving up; restart the Kindle (hold the power button) to get the UI back"
	exit 1
fi

# resume the framework first: the lipc calls below need it responsive
[ -e "$STATE/cvm" ] && killall -CONT cvm 2>/dev/null && sleep 1
[ -e "$STATE/awesome" ] && killall -CONT awesome 2>/dev/null
[ -e "$STATE/statusbar" ] && start statusbar >/dev/null 2>&1
# Put the saved screen back so the panel isn't left showing the terminal.
[ -s "$STATE/fb.dump" ] && cat "$STATE/fb.dump" >/dev/fb0 2>/dev/null
[ -e "$STATE/pillow" ] && lipc-set-prop com.lab126.pillow disableEnablePillow enable 2>/dev/null
# Ask the framework to show the home screen, which makes it redraw everything.
lipc-set-prop com.lab126.appmgrd start app://com.lab126.booklet.home 2>/dev/null

rm -rf "$STATE"
echo "restore.sh: Kindle UI restored"

# once the home screen has had time to draw, one full flashing refresh to clear terminal ghosting
sleep 2
[ -x "$RUN/inkterm" ] && "$RUN/inkterm" -F
exit 0
