#!/bin/sh
# Name: inkterm
# Author: inkterm
# Icon: /mnt/us/extensions/inkterm/icon.png
# DontUseFBInk
#
# Home screen shortcut for inkterm (a "scriptlet": the jailbreak hotfix shows .sh files in the
# documents folder as books; tapping it runs this). Starts inkterm like KUAL > inkterm >
# Start (landscape), using the settings in extensions/inkterm/inkterm.conf.
# DontUseFBInk stops the hotfix from printing this script's output over the terminal.
if [ -f /mnt/us/extensions/inkterm/bin/start.sh ]; then
	/bin/sh /mnt/us/extensions/inkterm/bin/start.sh -r 1
else
	echo "inkterm isn't installed: copy the inkterm folder to extensions/ on the Kindle" >/mnt/us/inkterm-shortcut-error.txt
fi
