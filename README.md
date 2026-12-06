# inkterm

A low-latency terminal for jailbroken Kindles, meant for use with a Bluetooth keyboard
(e.g. as an e-ink screen for `mosh`/`ssh`).

- **inkdisplay** (`inkterm/inkdisplay.c`): pushes changed character cells to the e-ink panel via
  [FBInk](https://github.com/NiLuJe/FBInk). A2 waveform while typing (~150 ms on a 2022 Kindle),
  GL16 cleanup when idle, occasional GC16 flash.
- **inkterm** (`inkterm/inkterm.c`): [libvterm](https://www.leonerd.org.uk/code/libvterm/) terminal
  in a pty, keyboard read straight from evdev.
- **typewriter**: latency test harness.

## Build (macOS or Linux with Docker)

    sh build.sh

Produces static ARM binaries in `out/` and copies them into `kindle/extensions/inkterm/bin/`.

## Install

Copy `kindle/extensions/inkterm` into the Kindle's `extensions/` folder, then use
KUAL → inkterm → Start. Pair the keyboard first (e.g. kindle-hid-passthrough).

## Run by hand

    inkterm -k auto -s 2 -- mosh you@host

See `inkterm -h` and the header comment in `inkterm/inkterm.c` for options.
