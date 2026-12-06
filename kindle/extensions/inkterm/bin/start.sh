#!/bin/sh
# KUAL entry point. Starts an inkterm session in the background and returns at once,
# so KUAL can close.
#   start.sh [-r ROTATION] [-w COLUMNS | -p POINTS] [-s SIZE] [-m freeze|stop|pause] [-t] [-L]
#     ROTATION  quarter turns from the Kindle's normal orientation: 0 as is (portrait),
#               1 landscape, 3 landscape the other way, 2 upside down
#               (default: what you last chose in inkterm's menu, else 1)
#     COLUMNS   font size given as columns across the short side of the screen (default: what you last chose in inkterm's menu, else 48 = same size as kterm)
#     POINTS    font size in points instead
#     -L        Kindle shell even if SSH_HOST is set in inkterm.conf
#     -t        typing latency test instead of a shell (shows the result on screen at the end)
#     SIZE      bitmap font scaling, only used if no TrueType font is found (default 2)
#     MODE      freeze: pause the Kindle UI and its Java framework while inkterm runs (default;
#                       nothing else can draw, quick to resume)
#               stop:   stop the Kindle framework entirely (reliable, but slow to come back on exit)
#               pause:  only hide the status bar and pause the window manager (0.2 behaviour)
D=/mnt/us/extensions/inkterm
ROT=
SIZE=2
PT=
COLS=
MODE=freeze
TEST=
LOCAL=
while [ $# -gt 0 ]; do
	case $1 in
		-r) ROT="${2:-}"; shift 2 ;;
		-s) SIZE="${2:-2}"; shift 2 ;;
		-p) PT="${2:-8}"; COLS=; shift 2 ;;
		-w) COLS="${2:-48}"; PT=; shift 2 ;;
		-t) TEST=1; shift ;;
		-L) LOCAL=1; shift ;;
		-m) MODE="${2:-freeze}"; shift 2 ;;
		*) shift ;;
	esac
done
# Run the session in its own process session, so it survives KUAL closing and the framework
# stopping (which signals the processes it started).
if command -v setsid >/dev/null 2>&1; then
	setsid nohup /bin/sh "$D/bin/session.sh" "$ROT" "$SIZE" "$MODE" "$PT" "$COLS" "$TEST" "$LOCAL" >"$D/inkterm.log" 2>&1 </dev/null &
else
	nohup /bin/sh "$D/bin/session.sh" "$ROT" "$SIZE" "$MODE" "$PT" "$COLS" "$TEST" "$LOCAL" >"$D/inkterm.log" 2>&1 </dev/null &
fi
