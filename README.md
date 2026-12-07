# inkterm

A low-latency terminal for jailbroken Kindles, meant for use with a Bluetooth keyboard
(e.g. as an e-ink screen for `mosh`/`ssh`).

- **inkdisplay** (`inkterm/inkdisplay.c`): pushes changed character cells to the e-ink panel via
  [FBInk](https://github.com/NiLuJe/FBInk). A2 waveform while typing (~150 ms on a 2022 Kindle),
  GL16 cleanup when idle, occasional GC16 flash.
- **inkterm** (`inkterm/inkterm.c`): [libvterm](https://www.leonerd.org.uk/code/libvterm/) terminal
  in a pty, keyboard read straight from evdev.
- **typewriter**: latency test harness.

## How responsive is it?

Measured on a 2022 Kindle (11th gen, MediaTek) with a Bluetooth keyboard, typing a steady stream of
digits, from key press to the character being fully drawn:

| | inkterm | kterm |
|---|---|---|
| Typical delay | ~165 ms (worst ~290 ms) | ~200–250 ms for a single key, rising to ~600–900 ms when typing continuously |
| Screen updates | one per keystroke | batched, about two a second |

inkterm's figure is its own measurement (KUAL → inkterm → Typing latency test, 25 keys) and matches a
60 fps video of the same session; kterm's comes from a 60 fps video, using the keyboard's click
sounds for the key press times. That's one device and a small sample, so read it as "noticeably more
immediate when typing quickly" rather than as a precise benchmark.

The difference is mostly in approach. kterm is a general-purpose GTK terminal that draws through the
Kindle's own graphics stack and lets the system decide how to refresh the screen, which gives it
smooth greyscale text, an on-screen keyboard and no special setup. inkterm is built only for use
with a physical keyboard: it talks to the e-ink controller directly through FBInk, refreshes just
the changed characters with the fastest black-and-white mode (A2), and cleans up with a greyscale
refresh once you pause.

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
