#!/bin/sh
killall inkterm 2>/dev/null
# in case it was started with -p and the Kindle UI is still paused
killall -CONT cvm 2>/dev/null
