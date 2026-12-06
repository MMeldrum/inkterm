#!/bin/sh
# One inkterm session: take the screen from the Kindle UI, run inkterm, give the screen back.
#   session.sh ROTATION SIZE MODE POINTS COLUMNS TEST        (see start.sh)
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
ROT="${1:-}"
SIZE="${2:-2}"
MODE="${3:-freeze}"
PT="${4:-}"
COLS="${5:-}"
TEST="${6:-}"
LOCAL="${7:-}"
# Rotation / text size not given: use what was last chosen in inkterm's menu, else the defaults.
STATEFILE="$D/inkterm.state"
STATE_ROT=; STATE_COLS=; STATE_PT=; STATE_DARK=
[ -f "$STATEFILE" ] && . "$STATEFILE"
[ -z "$ROT" ] && ROT="${STATE_ROT:-1}"
if [ -z "$PT" ] && [ -z "$COLS" ]; then
	if [ -n "$STATE_PT" ]; then PT="$STATE_PT"; else COLS="${STATE_COLS:-48}"; fi
fi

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
# Settings: built-in defaults, then inkterm.conf.default (shipped), then inkterm.conf (yours).
FLASH_SCREENS=2
IDLE_MS=1500
FONT=
BOLD_FONT=
ITALIC_FONT=
BOLD_ITALIC_FONT=
SMALL_WFM=A2
LARGE_WFM=GC16
LARGE_FRACTION=0.25
KEEP_AWAKE=1
KEYMAP=uk-mac
VISUAL_BELL=1
TOUCH=1
TOUCH_FIXES=
TOUCH_DEBUG=0
SSH_HOST=
SSH_PORT=22
SSH_KEY=
DARK=0
[ -f "$D/inkterm.conf.default" ] && . "$D/inkterm.conf.default"
[ -f "$D/inkterm.conf" ] && . "$D/inkterm.conf"
echo "session.sh: settings SMALL_WFM=$SMALL_WFM LARGE_WFM=$LARGE_WFM LARGE_FRACTION=$LARGE_FRACTION FLASH_SCREENS=$FLASH_SCREENS IDLE_MS=$IDLE_MS KEYMAP=$KEYMAP VISUAL_BELL=$VISUAL_BELL TOUCH=$TOUCH${TOUCH_FIXES:+ TOUCH_FIXES=$TOUCH_FIXES} FONT=${FONT:-auto}${SSH_HOST:+ SSH_HOST=$SSH_HOST}"

# Font: the same one kterm gets when it asks for "Monospace", unless FONT is set.
FONT="${INKTERM_FONT:-$FONT}"
if [ -z "$FONT" ] && command -v fc-match >/dev/null 2>&1; then
	FONT=$(fc-match -f '%{file}' Monospace 2>/dev/null)
fi
if [ -n "$FONT" ] && [ -f "$FONT" ]; then
	if [ -n "$COLS" ]; then set -- -T "$FONT" -C "$COLS"; else set -- -T "$FONT" -P "$PT"; fi
	# bold / italic / bold italic: the matching files, where the font system has different ones
	style_font() { # style_font SETTING FC_STYLE OPTION
		f="$1"
		if [ -z "$f" ] && command -v fc-match >/dev/null 2>&1; then
			f=$(fc-match -f '%{file}' "Monospace:$2" 2>/dev/null)
		fi
		if [ -n "$f" ] && [ -f "$f" ] && [ "$f" != "$FONT" ]; then
			STYLE_ARGS="$STYLE_ARGS $3 $f"
			STYLES="$STYLES $2"
		fi
	}
	STYLE_ARGS=
	STYLES=
	style_font "$BOLD_FONT" bold -B
	style_font "$ITALIC_FONT" italic -I
	style_font "$BOLD_ITALIC_FONT" bold:italic -J
	# shellcheck disable=SC2086 # font paths on the Kindle have no spaces
	set -- "$@" $STYLE_ARGS
else
	echo "session.sh: no TrueType monospace font found (fc-match: '$FONT'), using the bitmap font"
	set -- -s "$SIZE"
fi
echo "session.sh: $("$RUN/inkterm" -V), rotation $ROT, mode $MODE, font ${FONT:-bitmap} ${COLS:+$COLS columns}${PT:+${PT}pt}, styles:${STYLES:- none}"

# Let KUAL close before we take over.
sleep 1

# Keep the Kindle awake while inkterm runs (powerd is separate from the framework, so this works in
# every mode). Remember the previous value so restore.sh can put it back.
if [ "$KEEP_AWAKE" = 1 ]; then
	PREV=$(lipc-get-prop com.lab126.powerd preventScreenSaver 2>/dev/null | tr -cd "0-9")
	if lipc-set-prop com.lab126.powerd preventScreenSaver 1 2>/dev/null; then
		echo "${PREV:-0}" >"$STATE/awake"
		echo "session.sh: keeping the Kindle awake"
	fi
fi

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
[ "$VISUAL_BELL" = 0 ] && set -- -n "$@"
[ "${STATE_DARK:-$DARK}" = 1 ] && set -- -d "$@"
if [ "$TOUCH" = 1 ]; then
	[ "$TOUCH_DEBUG" = 1 ] && set -- -D "$@"
	[ -n "$TOUCH_FIXES" ] && set -- -X "$TOUCH_FIXES" "$@"
	set -- -x auto "$@"
fi

if [ -z "$TEST" ] && [ -z "$LOCAL" ] && [ -n "$SSH_HOST" ]; then
	set -- "$@" -- /bin/sh "$D/bin/connect.sh" "$SSH_HOST" "$SSH_PORT" "$SSH_KEY"
fi

if [ -n "$TEST" ]; then
	# Typing latency test: a "program" that just lets the terminal echo what you type.
	set -- "$@" -- /bin/sh -c 'printf "Typing latency test\r\n\r\nType anything (Enter for new lines).\r\nWhen done: Enter, then Ctrl-D.\r\n\r\n"; exec cat >/dev/null'
fi
"$RUN/inkterm" -k auto -S "$STATEFILE" -K "$KEYMAP" -r "$ROT" -g "$FLASH_SCREENS" -c "$IDLE_MS" -w "$SMALL_WFM" -W "$LARGE_WFM" -l "$LARGE_FRACTION" "$@"
echo "session.sh: inkterm exited with status $?"

if [ -n "$TEST" ]; then
	RESULT=$(grep "typing latency" "$D/inkterm.log" | tail -1 | sed 's/^inkterm: typing latency: //')
	"$RUN/inkterm" -M "Typing latency: ${RESULT:-no result}"
	sleep 8
fi

/bin/sh "$D/bin/restore.sh"
