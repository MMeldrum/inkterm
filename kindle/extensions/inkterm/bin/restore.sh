#!/bin/sh
# Give the screen back to the Kindle UI. Safe to run more than once: it only undoes
# what session.sh recorded in $STATE.
RUN=/var/tmp/inkterm-run
STATE=$RUN/state
[ -e "$STATE/active" ] || exit 0

[ -e "$STATE/awesome" ] && killall -CONT awesome 2>/dev/null
[ -e "$STATE/statusbar" ] && start statusbar >/dev/null 2>&1
# Put the saved screen back so the panel isn't left showing the terminal.
[ -s "$STATE/fb.dump" ] && cat "$STATE/fb.dump" >/dev/fb0 2>/dev/null
[ -e "$STATE/pillow" ] && lipc-set-prop com.lab126.pillow disableEnablePillow enable 2>/dev/null
# Ask the framework to show the home screen, which makes it redraw everything.
lipc-set-prop com.lab126.appmgrd start app://com.lab126.booklet.home 2>/dev/null

rm -rf "$STATE"
echo "restore.sh: Kindle UI restored"

# Belt and braces: once the home screen has had time to draw, do one full flashing refresh
# so no terminal ghosting is left on the panel.
sleep 2
[ -x "$RUN/inkterm" ] && "$RUN/inkterm" -F
exit 0
