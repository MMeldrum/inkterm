#!/bin/sh
# Build inkterm and copy the KUAL extension to the Kindle over Wi-Fi.
#
#   sh deploy.sh KINDLE_IP [PORT]        PORT defaults to 2222 (KOReader's SSH server)
#
# On the Kindle, start an SSH server first: KOReader > Settings > Network > SSH server
# (port 2222), or usbnetlite with USE_WIFI="true" (port 22).
# Set SKIP_BUILD=1 to copy the existing build without rebuilding.
set -eu
cd "$(dirname "$0")"

IP="${1:-}"
PORT="${2:-2222}"
if [ -z "$IP" ]; then
	echo "usage: sh deploy.sh KINDLE_IP [PORT]" >&2
	exit 2
fi

if [ "${SKIP_BUILD:-0}" != 1 ]; then
	sh build.sh
	grep -q "^== done" build.log || { echo "deploy: build failed, see build.log" >&2; exit 1; }
fi
[ -x kindle/extensions/inkterm/bin/inkterm ] || { echo "deploy: no built inkterm in kindle/extensions/inkterm/bin" >&2; exit 1; }

echo "== checking the Kindle is reachable on $IP:$PORT"
if ! nc -z -G 5 "$IP" "$PORT" 2>/dev/null && ! nc -z -w 5 "$IP" "$PORT" 2>/dev/null; then
	echo "deploy: nothing listening on $IP:$PORT. Is the Kindle awake, on Wi-Fi, with its SSH server running?" >&2
	exit 1
fi

SSH="ssh -p $PORT -o ConnectTimeout=10 -o StrictHostKeyChecking=accept-new -o ServerAliveInterval=5"
echo "== copying extension and home screen shortcut to the Kindle (version $(cat VERSION))"
# The Kindle has no scp, so stream a tar archive over ssh. One connection: copy, then show the result.
tar -C kindle --exclude '*.log' --exclude 'inkterm.conf' --exclude 'inkterm.state' -cf - extensions/inkterm documents/inkterm.sh |
	$SSH root@"$IP" 'tar -C /mnt/us -xf - && sync && ls -la /mnt/us/extensions/inkterm/bin /mnt/us/documents/inkterm.sh && grep -o "<version>[^<]*" /mnt/us/extensions/inkterm/config.xml'
echo "== deployed. Close KOReader and start inkterm from KUAL."
