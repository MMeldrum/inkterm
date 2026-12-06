#!/bin/sh
# Launch inkterm on the e-ink screen with the Bluetooth keyboard. Log: /mnt/us/extensions/inkterm/inkterm.log
D=/mnt/us/extensions/inkterm
# copy to /tmp so it runs even if the USB drive area doesn't allow executing files
cp "$D/bin/inkterm" /tmp/inkterm && chmod +x /tmp/inkterm
SIZE="-s 2"
[ "${1:-}" = "-s" ] && SIZE="-s ${2:-2}"
cd /mnt/us
nohup /tmp/inkterm -k auto $SIZE >"$D/inkterm.log" 2>&1 &
