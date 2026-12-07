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

Over Wi-Fi (start KOReader's SSH server on the Kindle first):

    sh deploy.sh KINDLE_IP             # port 2222 by default; add 22 for usbnetlite

Or by hand:


Copy `kindle/extensions/inkterm` into the Kindle's `extensions/` folder (replace any older copy),
and `kindle/documents/inkterm.sh` into its `documents/` folder for a home screen shortcut (needs the
jailbreak hotfix's scriptlet support). Then tap "inkterm" in the library, or use KUAL → inkterm → Start. Pair the keyboard first (e.g. kindle-hid-passthrough).

While inkterm runs, the launcher pauses the Kindle UI and its Java framework so nothing else draws
on the screen, and resumes them when you exit the shell. The KUAL menu has landscape and portrait
entries, and a fallback that stops the Kindle framework entirely (more drastic, slow to come back). Log:
`extensions/inkterm/inkterm.log`.

## Settings

Put overrides in `extensions/inkterm/inkterm.conf` on the Kindle (see `inkterm.conf.default` for
the list), e.g. `FLASH_SCREENS=1` for less ghosting after scrolling. `deploy.sh` never overwrites it.

## Connect straight to another computer

Set `SSH_HOST=user@host` in `extensions/inkterm/inkterm.conf` (the host needs an SSH server, e.g.
Remote Login on macOS). Starting inkterm then opens an ssh session there instead of a Kindle shell; if
the connection drops it offers to reconnect (automatically after 10 s), and logging out ends inkterm.
Use the host's IP address: the Kindle probably can't resolve `.local` names. For no password prompt,
make a key on the Kindle (`dropbearkey` for Dropbear), add its public half to the host's
`~/.ssh/authorized_keys`, and set `SSH_KEY=` to the key file (keep it under `/var/local`, not the FAT
USB drive). KUAL → inkterm → "Kindle shell" ignores SSH_HOST.

## Run by hand

    inkterm -k auto -r 1 -T /path/to/mono.ttf -P 8 -- mosh you@host   # -r 1 = landscape (quarter turn)

See `inkterm -h` and the header comment in `inkterm/inkterm.c` for options.
