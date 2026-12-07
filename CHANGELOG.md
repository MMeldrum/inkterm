# Changelog

## 0.8.7 - 2026-12-07
Fixes
- Caps Lock light out of step (lit when off, unlit when on). While inkterm holds the keyboard the kernel
  no longer drives its lights, so the light kept whatever state it had. inkterm now sets the light
  itself: off when it opens the keyboard (matching its own state), on/off with each Caps Lock press,
  and off again on exit. Keyboards are opened read-write for this (read-only still works, without the light).

## 0.8.6 - 2026-12-07
- Made the repo generic: placeholders instead of a specific Kindle IP in the README, "another computer"
  instead of "your Mac" for `SSH_HOST` (macOS Remote Login given as an example), and the keyboard
  layout default is back to `us`. Put `KEYMAP=uk-mac` (or `uk`) in your inkterm.conf to keep a UK layout.

## 0.8.5 - 2026-12-07
Fixes
- Ctrl+C ended the inkterm session (it exited cleanly, so not a crash). inkterm now ignores SIGINT itself
  (set after the shell starts, so Ctrl+C still interrupts programs in the terminal), and the log says
  why inkterm stopped: the shell exited (with its status), was killed by a signal, or inkterm was
  told to stop (KUAL Stop).

## 0.8.4 - 2026-12-06
- Dropbear (the Kindle's ssh client): known hosts are kept in `/var/local/inkterm/.ssh/known_hosts`
  (persistent) by giving dbclient that as its HOME, since it has no option to move the file.
  inkterm.conf explains making a key with `dropbearkey` and using the Mac's IP address.

## 0.8.3 - 2026-12-06
- OpenSSH: host keys are remembered in `/var/local/inkterm/known_hosts` (persistent), so connecting
  doesn't ask about the host's authenticity again after a reboot. inkterm.conf explains where to keep
  `SSH_KEY` (/var/local, not the FAT USB drive, where OpenSSH rejects keys as world-readable).

## 0.8.2 - 2026-12-06
New
- Dark mode: white text on black, done in software so it works on any panel. Toggle with the menu's
  "6 Dark mode" (remembered), or `DARK=1` in inkterm.conf; `inkterm -d`. Menu items after it moved down:
  7 Full refresh, 8 Exit, 9 Close.

## 0.8.1 - 2026-12-06
New
- Frontlight in the menu: "4 Light brighter" / "5 Light dimmer" (current level shown), in steps of 2 up to
  the Kindle's maximum (powerd `flIntensity` / `flMaxIntensity`). The menu stays open so you can press
  them repeatedly. The other items moved down: 6 Full refresh, 7 Exit, 8 Close.

## 0.8.0 - 2026-12-06
New
- Connect straight to another machine: set `SSH_HOST=you@your-mac.local` (and optionally `SSH_PORT`,
  `SSH_KEY`) in inkterm.conf, and inkterm opens an ssh session there instead of a Kindle shell.
  Keepalives (OpenSSH `ServerAliveInterval`, Dropbear `-K`) notice a dead link; when the connection
  drops it reconnects after 10 s (or press r now, l for a local Kindle shell, q to quit). Logging out
  normally ends inkterm.
- KUAL: "Start (landscape, Kindle shell even if SSH_HOST is set)"; `start.sh -L`.

## 0.7.4 - 2026-12-06
- The default keyboard layout is now `uk-mac` (Apple UK). `KEYMAP=us` or `uk` in inkterm.conf for others.

## 0.7.3 - 2026-12-06
Fixes
- Stray characters in the menu between "6 Close menu" and the help line: that line of the menu box was
  never filled in, so it showed leftover memory. Every line of the box now starts blank.

## 0.7.2 - 2026-12-06
- The menu's title line shows the battery level (`+` while charging) and the time, since the Kindle's
  status bar is hidden while inkterm runs. Battery comes from the kernel's power_supply, or from
  powerd's `battLevel` if that isn't available.

## 0.7.1 - 2026-12-06
New
- Touch: a **two-finger tap** anywhere opens or closes the menu; while it's open, tap an item to choose
  it, or tap outside to close. Swipes and long presses are ignored. The touchscreen is held exclusively
  while inkterm runs, so taps don't reach the Kindle UI when it resumes.
- Settings: `TOUCH=0` turns touch off; `TOUCH_DEBUG=1` logs every tap (raw and mapped) to inkterm.log;
  `TOUCH_FIXES=` (swap, invx, invy, rot1-3) corrects the mapping if taps land on the wrong item.
  `inkterm -x/-X/-D`. inkdisplay: `ink_view_size()`, `ink_cell_at()`.

## 0.7.0 - 2026-12-06
New
- Menu: press **F11** (on the Bluetooth keyboard, or in an SSH session you started inkterm from) to open
  it over the terminal: 1 Rotate (quarter turn), 2 Larger text, 3 Smaller text, 4 Full refresh,
  5 Exit inkterm, 6 Close menu. Up/Down + Enter, or press the number; Esc/F11 closes. Keys don't reach
  the program while it's open, and the terminal keeps updating around it.
- Rotation and text size change live: the display reopens and the terminal is resized, so programs
  (vim, tmux, ...) redraw to fit.
- Your choices are remembered in `extensions/inkterm/inkterm.state` and used the next time inkterm is
  started without explicit settings (the home screen shortcut). KUAL entries still use what they say.
- inkdisplay: overlay API (`ink_overlay_show/hide`, drawn with GC16) and `ink_reopen()`.
- `inkterm -S FILE` (state file).

## 0.6.2 - 2026-12-06
- Visual bell: when a program rings the bell (Ctrl-G, a tab completion with no match, ...) the screen
  briefly flashes inverted (two quick A2 refreshes, then the usual cleanup), at most about once a second.
  `VISUAL_BELL=0` in inkterm.conf or `inkterm -n` turns it off.

## 0.6.1 - 2026-12-06
- Italics and underline. Italic and bold italic text use the matching font files (KindleBlackboxItalic and
  BoldItalic, found via fc-match; `ITALIC_FONT=` / `BOLD_ITALIC_FONT=` override; `inkterm -I/-J`), falling
  back to the closest style available. Underlined text gets a line along the bottom of its cells
  (white on inverse text), including underlined spaces.

## 0.6.0 - 2026-12-06
- Bold text. Bold cells (`ls --color`, git, vim, tmux, shell prompts) are drawn with the bold version
  of the font. The launcher finds it like kterm's font (`fc-match 'Monospace:bold'`, i.e.
  KindleBlackboxBold); `BOLD_FONT=` in inkterm.conf overrides it; `inkterm -B FILE`.

## 0.5.3 - 2026-12-06
- Keyboard layouts for the Bluetooth keyboard: `KEYMAP=us` (default), `uk` (UK PC: " on Shift+2,
  £ on Shift+3, @ on Shift+', # and ~ beside Enter, \\ and | beside left Shift, ¬ on Shift+`,
  € on AltGr+4) or `uk-mac` (Apple UK: £ on Shift+3, # on Option+3, € on Option+2, § and ± on
  the extra key) in inkterm.conf; `inkterm -K`. Keys now map to Unicode characters.

## 0.5.2 - 2026-12-06
- The Kindle stays awake while inkterm runs (`lipc-set-prop com.lab126.powerd preventScreenSaver 1`),
  so it doesn't go to the screensaver or drop Wi-Fi mid-session. The previous setting is restored on
  exit. `KEEP_AWAKE=0` in inkterm.conf turns this off.

## 0.5.1 - 2026-12-06
Fixes
- KUAL "Typing latency test" did nothing: the old `typewriter` reads keys from its standard input,
  which is empty when started from KUAL, and it had none of the later launcher improvements.
  The test is now an inkterm session (landscape, your font, Kindle UI paused) running a simple echo;
  press Enter then Ctrl-D to finish, and the result shows on screen for a few seconds.

New
- inkterm measures keypress-to-screen latency (from the keyboard event's kernel timestamp to the
  refresh completing, so it includes the shell's echo) and logs it on exit, in normal sessions too:
  `inkterm: typing latency: N keys, avg X ms, worst Y ms`.
- `ink_note_input()` in inkdisplay for this; `ink_stats` gains `keys`, `key_avg_ms`, `key_max_ms`.
- `typewriter` is no longer copied to the Kindle (still built into `out/` as a dev tool).

## 0.5.0 - 2026-12-06
New
- Home screen shortcut: `documents/inkterm.sh` is a scriptlet (supported by the Universal Hotfix that
  comes with current jailbreaks). It shows up in the library as a book called "inkterm" with a terminal
  icon; tapping it starts inkterm in landscape, with your `inkterm.conf` settings.
- `deploy.sh` copies the shortcut along with the extension.

## 0.4.6 - 2026-12-06
- Build: FBInk is pinned to the commit 0.4.x was built and tested with (`bab62e9`, newer than the
  v1.25.0 release) instead of whatever is newest, so builds are reproducible. Upgrading FBInk is now
  a one-line change in `build-in-container.sh`. Also silences "fatal: No names found, cannot describe
  anything." (FBInk's version stamp couldn't find a tag in the shallow clone; it's now passed in).

## 0.4.5 - 2026-12-06
- Scrolling ghosting, properly this time. A2 only moves pixels from black/white to black/white
  (FBInk's own description), so redrawing anti-aliased text with it leaves residue that piles up as
  you scroll. Updates are now split by size: small ones (typing, cursor) still use A2 for speed,
  large ones (at least 1/4 of the terminal: scrolling, redraws) use GC16 without a flash, which
  goes "from any to any" with the least ghosting (~480 ms per scroll instead of ~150 ms).
- Settings / options: `SMALL_WFM` (`-w`), `LARGE_WFM` (`-W`): A2, DU, GL16, GC16, REAGL, AUTO;
  `LARGE_FRACTION` (`-l`).

## 0.4.4 - 2026-12-06
- Settings file. The launcher reads `extensions/inkterm/inkterm.conf.default` (shipped) and then
  `extensions/inkterm/inkterm.conf` (yours: create it to override anything; deploys never touch it).
  Settings: `FLASH_SCREENS` (inkterm `-g`), `IDLE_MS` (`-c`), `FONT`.

## 0.4.3 - 2026-12-06
- Less ghosting after scrolling. Scrolling redraws the whole terminal with A2, which ghosts more than
  the non-flashing GL16 cleanup can remove. inkterm now keeps track of how much of the terminal has been
  redrawn with A2 since the last full refresh; once that reaches 2 full screens, the next idle cleanup
  is a full flashing GC16 refresh instead. Typing alone almost never reaches it.
  `inkterm -g N` sets the threshold in screens (`-g 0` turns it off). F12 still flashes on demand.

## 0.4.2 - 2026-12-06
- Corrected the default text size: kterm shows 65 x 26 in landscape (about 22 px per character),
  which is 48 columns across the short side, so the default is now `-C 48` (was 60, measured
  from inkterm by mistake). KUAL "larger text" is 40 columns.

## 0.4.1 - 2026-12-06
- Size the font by columns. New `inkterm -C N` sizes the
  font so N columns fit across the screen's short side, so text is the same physical size in
  portrait and landscape. The launcher defaults to 60; KUAL "larger text" is 50.
  `start.sh -w COLUMNS` or `-p POINTS` to choose.

## 0.4.0 - 2026-12-06
New
- TrueType/OpenType fonts, like kterm: `inkterm -T font.ttf -P points`. The character cell size is
  measured from the font, and the grid is centred on the screen. Text is anti-aliased; while typing,
  A2 shows it in pure black and white, and the idle GL16 cleanup restores the smooth edges.
- The launcher uses the same font kterm gets for "Monospace" (via `fc-match`) at 8 pt, kterm's default.
  Override with `INKTERM_FONT=/path/font.ttf`; falls back to the bitmap font if none is found.
- KUAL: "Start (landscape, larger text)" is now 10 pt. `start.sh -p POINTS` sets any size.

## 0.3.1 - 2026-12-06
Fixes
- Landscape came out as upside-down portrait: the Kindle's upright orientation isn't framebuffer
  rotation 0. `-r` is now relative to the orientation at startup (1 and 3 = quarter turns either
  way, 2 = half turn); the actual rotation values are logged.
- Exiting was very slow with the framework fully stopped (it restarts the whole Kindle UI).
  New default mode **freeze**: hide the status bar, pause the window manager *and* pause the Java
  framework (`cvm`), so nothing can draw over the terminal, and resuming on exit is quick.
  The full stop is still in KUAL as "Start (landscape, full UI stop: slow to exit)".
- Full-stop mode: shows "Restarting the Kindle UI..." on screen while it comes back, waits for it,
  retries the start once, and logs the result.

New
- `inkterm -M TEXT` shows a centred message and exits (used by the launcher).

## 0.3.0 - 2026-12-06
New
- Landscape: `inkterm -r 0-3` rotates the screen while running (0 portrait, 1 landscape,
  2 portrait upside down, 3 landscape the other way) and restores the rotation on exit.
  KUAL menu: Start (landscape), Start (landscape, other way up), Start (portrait),
  Start (landscape, larger text).
- `deploy.sh KINDLE_IP [PORT]`: build and copy the KUAL extension to the Kindle over Wi-Fi (SSH + tar).

Fixes
- Home screen artefacts reappearing after a clean start: the Kindle framework kept drawing in the
  background. The launcher now stops the framework while inkterm runs (`stop lab126_gui`, as
  KOReader's `--framework_stop` does) and restarts it on exit, which also redraws the home screen.
  If stopping fails it falls back to the 0.2 pause method; that method is also available as
  KUAL > Start (landscape, keep Kindle UI paused instead of stopped).
- The session runs in its own process session (`setsid`) so it survives KUAL closing and the
  framework stopping.

## 0.2.1 - 2026-12-06
Fixes
- 0.2.0 didn't start on the Kindle. There `/tmp` and `/var/tmp` are the same folder, so the session
  folder (`/var/tmp/inkterm`) collided with the binary copy (`/tmp/inkterm`), including the copy
  0.1.0 left behind. Everything kept at runtime now lives in `/var/tmp/inkterm-run`
  (binary copy + `state/` markers), and the old leftover file is removed.
- `session.sh` stops with a clear message in the log if it can't set up, instead of the shell
  exiting silently; it also logs the inkterm version.
- KUAL → Stop clears a stale "session active" marker (e.g. after a crash or power loss).
- Build: binaries are stripped before being copied into the extension folder (~15% smaller).

## 0.2.0 - 2026-12-06
Fixes
- Kindle home screen content (e.g. book titles) no longer shows through on start: the whole
  framebuffer is cleared, including the margins outside the character grid.
- The Kindle UI is properly put back on exit, whether you quit the shell or use KUAL → Stop.

Changes
- New launcher (`session.sh` / `restore.sh`), following KOReader's approach for current firmware:
  hides the status bar (pillow), stops the `statusbar` job where present, pauses the window manager
  (`awesome`) while inkterm runs; on exit undoes all of that, restores the saved screen, reopens the
  home screen and does one full refresh.
- `inkterm -V` prints the version (also logged at startup); version comes from the `VERSION` file.
- `inkterm -F` does a single full flashing refresh and exits (used by the launcher on exit).

## 0.1.0 - 2026-12-06
First working version on a 2022 Kindle (11th gen, MediaTek), jailbroken.
- inkdisplay: e-ink cell display on FBInk. A2 refresh of the changed area while typing,
  keystrokes coalesced while an update is in flight, GL16 cleanup after idle, periodic GC16 flash.
- inkterm: libvterm terminal in a pty; Bluetooth/evdev keyboard (`-k auto`, US layout), F12 = full refresh.
- typewriter: keypress-to-panel latency test.
- Docker cross-build (Debian armhf toolchain + libvterm), static binaries.
- KUAL extension with start/stop menu.

Known issues: Kindle home screen content can remain visible on start; home screen isn't redrawn on exit.
