#!/bin/sh
# KUAL entry point. Starts an inkterm session in the background and returns at once,
# so KUAL can close.
#   start.sh [-r ROTATION] [-s SIZE] [-m stop|pause]
#     ROTATION  0 portrait, 1 landscape, 2 portrait upside down, 3 landscape the other way (default 1)
#     SIZE      font scaling (default 2)
#     MODE      stop: stop the Kindle framework while inkterm runs (default, nothing else can draw)
#               pause: only hide the status bar and pause the window manager (older behaviour)
D=/mnt/us/extensions/inkterm
ROT=1
SIZE=2
MODE=stop
while [ $# -gt 0 ]; do
	case $1 in
		-r) ROT="${2:-1}"; shift 2 ;;
		-s) SIZE="${2:-2}"; shift 2 ;;
		-m) MODE="${2:-stop}"; shift 2 ;;
		*) shift ;;
	esac
done
# Run the session in its own process session, so it survives KUAL closing and the framework
# stopping (which signals the processes it started).
if command -v setsid >/dev/null 2>&1; then
	setsid nohup /bin/sh "$D/bin/session.sh" "$ROT" "$SIZE" "$MODE" >"$D/inkterm.log" 2>&1 </dev/null &
else
	nohup /bin/sh "$D/bin/session.sh" "$ROT" "$SIZE" "$MODE" >"$D/inkterm.log" 2>&1 </dev/null &
fi
