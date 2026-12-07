#!/bin/sh
# Runs inside inkterm when SSH_HOST is set: a session on the remote computer, reconnecting if the
# connection drops. Exiting the remote shell normally ends inkterm.
#   connect.sh HOST [PORT] [KEYFILE]
HOST="$1"
PORT="${2:-22}"
KEY="${3:-}"

# Which client: OpenSSH's ssh, or Dropbear's (dbclient, sometimes installed as "ssh").
# Keepalives make a dead Wi-Fi link show up within ~45 s instead of hanging.
CLIENT=$(command -v ssh || command -v dbclient)
if [ -z "$CLIENT" ]; then
	echo "No ssh client found on the Kindle (looked for ssh and dbclient)."
	echo "Press Enter for a local shell."
	read -r _
	exec /bin/sh -l
fi
if "$CLIENT" -V 2>&1 | grep -qi openssh; then
	# Remember host keys on the persistent partition (root's home may not survive a reboot),
	# so the "authenticity of host" question is asked once, not after every restart.
	mkdir -p /var/local/inkterm 2>/dev/null
	set -- -p "$PORT" -o ServerAliveInterval=15 -o ServerAliveCountMax=3 \
		-o UserKnownHostsFile=/var/local/inkterm/known_hosts
else
	# Dropbear keeps known hosts in $HOME/.ssh/known_hosts and has no option to move it, so give it
	# a persistent HOME (root's home may not survive a reboot).
	mkdir -p /var/local/inkterm/.ssh 2>/dev/null
	CLIENT_HOME=/var/local/inkterm
	set -- -p "$PORT" -K 15
fi
[ -n "$KEY" ] && set -- "$@" -i "$KEY"

# Does this shell's read support a timeout (-t)? BusyBox and bash do; some shells don't.
HAVE_T=
if (read -r -t 1 _ </dev/null) 2>/dev/null || [ $? -eq 1 ]; then HAVE_T=1; fi

while :; do
	printf '\033[H\033[2JConnecting to %s...\r\n' "$HOST"
	if [ -n "${CLIENT_HOME:-}" ]; then
		HOME="$CLIENT_HOME" "$CLIENT" -t "$@" "$HOST"
	else
		"$CLIENT" -t "$@" "$HOST"
	fi
	status=$?
	# 0: you logged out normally. 255: the connection failed or dropped (any other
	# status is just the last remote command's, which also means a normal logout).
	[ "$status" -ne 255 ] && exit 0

	printf '\r\n\033[1mConnection to %s lost or failed.\033[0m\r\n' "$HOST"
	answer=
	if [ -n "$HAVE_T" ]; then
		printf 'Reconnecting in 10 s.  r = now, l = local shell, q = quit\r\n'
		read -r -t 10 answer
	else
		printf 'Enter = reconnect, l = local shell, q = quit\r\n'
		read -r answer
	fi
	case "$answer" in
		q*|Q*) exit 0 ;;
		l*|L*) printf 'Local shell (type exit to return to %s).\r\n' "$HOST"; /bin/sh -l ;;
	esac
done
