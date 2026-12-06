#!/bin/sh
# Give the screen back to the Kindle UI. Safe to run more than once: it only undoes
# what session.sh recorded in $STATE.
RUN=/var/tmp/inkterm-run
STATE=$RUN/state
[ -e "$STATE/active" ] || exit 0

if [ -e "$STATE/framework" ]; then
	# Restarting the framework redraws the whole UI (home screen) by itself.
	rm -rf "$STATE"
	cd / && start lab126_gui >/dev/null 2>&1
	echo "restore.sh: Kindle framework restarted"
	exit 0
fi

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
