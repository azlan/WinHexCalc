# AGENTS.md

## Entrypoints
- `hexcalc.cpp` / `hexcalc.h` are the core: `Evaluate::Eval(char*)` is a hand-written Pratt/TDOP parser with a character-level token scanner (no regex or parsing libraries). Everything else is a front end or tests.
- `winmain.cpp` is the Windows app (Win32 GUI, `WinMain`); `waylandmain.cpp` is the Linux alternative (`make linux` -> `./waylandcalc`). `main.cpp` is a console REPL that is in **no build file** (Makefile, .vcproj, .vcxproj) — edits there are not compiled by normal builds.
- The Wayland UI has no widget toolkit: controls are drawn into a `wl_shm` buffer with Cairo; `xdg-shell-protocol.{c,h}`, `xdg-decoration-protocol.{c,h}` and `plasma-window-management-protocol.{c,h}` are generated into `obj/linux/` by `wayland-scanner` at build time. The title bar is server-side decoration requested via `zxdg_decoration_manager_v1` (no fallback if the compositor lacks it). The "Always on Top" checkbox is functional on KWin via the vendored `protocols/plasma-window-management.xml` (KDE-specific, LGPL) `set_state(keep_above)` on our own window; it is a no-op on compositors without that global. Wayland has no portable keep-above request for `xdg_toplevel`.
- When adding a `.cpp`, update the Makefile (`SRC`/`OBJ`, plus `LINUX_OBJ` if shared) and `hexcalc.vcxproj` (and legacy `hexcalc.vcproj`) `ClCompile` lists.

## Build / test
- MSVC: open `hexcalc.sln`, build Debug|Win32 or Release|Win32 (v140 / v140_xp toolsets). Debug defines `_DEBUG`, runs `testHexCalc()` at GUI startup, and attaches a console via pragma; Release runs neither.
- MinGW: `make CC=x86_64-w64-mingw32-g++`. The Makefile hardcodes `CC=g++`, so `CC=... make` is ignored; plain `make` fails on Linux (`windows.h`). `DEBUG=yes` only changes flags — it does not define `_DEBUG` or run tests.
- Linux/Wayland: `make linux` builds `./waylandcalc` (requires `wayland-client`, `wayland-protocols`, `cairo`, `xkbcommon` via pkg-config). Generated xdg-shell code lives in `obj/linux/`. Keyboard symbols come from the compositor keymap via libxkbcommon (mmap the keymap fd — `read()` returns EOF here), so symbols/shift/layout work; the hardcoded table is only a fallback. KWin here sends raw evdev keycodes, so the UI adds +8 before xkbcommon; set `WINHEXCALC_KEYCODE_OFFSET=0` for compositors that already follow the spec.
- On this machine two legacy source issues still block a clean MinGW build: `#include <commctrl.h >` (trailing space in `winmain.cpp`) and `strcmp` without `<cstring>` in `test.cpp`. Fixing those makes `make CC=x86_64-w64-mingw32-g++` succeed; the old `std::regex` link error is gone now that parsing is hand-written.
- Linux test run (no test target exists): `g++ -I. -include cstring main.cpp hexcalc.cpp test.cpp -o /tmp/hexcalc-cli && /tmp/hexcalc-cli </dev/null`. `main.cpp` calls `testHexCalc()` unconditionally; no abort/assert failure means the suite passed.

## Evaluator / test quirks
- Integer-only (`int64_t`): decimal, `0xNN` / `NNh`, `0bN` / `Nb`, octal `0NNN`, up to 8 ASCII letters packed as a word. Operators `+ - * / ^ & |` (bitwise all share one precedence level, unary binds tightest), parentheses. Fractional tests in `test.cpp` are commented out deliberately. Only `' '` is skipped between tokens, not tabs/newlines.
- `Eval(char*)` keeps token positions as pointers into the caller's mutable buffer and returns 0 on trailing-token/unmatched-paren errors; check `GetErr()` / `GetErrPos()`. Only the last error encountered is reported (documented in `test.cpp`).
- `test.cpp` relies on a GCC `-Wwrite-strings` pragma to pass string literals to `Eval(char*)`; MSVC relies on `_CRT_SECURE_NO_WARNINGS`.
