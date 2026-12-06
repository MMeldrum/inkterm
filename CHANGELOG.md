# Changelog

## 0.1.0 - 2026-12-06
First working version on a 2022 Kindle (11th gen, MediaTek), jailbroken.
- inkdisplay: e-ink cell display on FBInk. A2 refresh of the changed area while typing,
  keystrokes coalesced while an update is in flight, GL16 cleanup after idle, periodic GC16 flash.
- inkterm: libvterm terminal in a pty; Bluetooth/evdev keyboard (`-k auto`, US layout), F12 = full refresh.
- typewriter: keypress-to-panel latency test.
- Docker cross-build (Debian armhf toolchain + libvterm), static binaries.
- KUAL extension with start/stop menu.

Known issues: Kindle home screen content can remain visible on start; home screen isn't redrawn on exit.
