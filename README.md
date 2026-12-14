# WinHexCalc

A small integer calculator for programmers. Type an expression mixing
decimal, hexadecimal, binary, and octal literals, and it evaluates as you
type, showing the result simultaneously as signed, unsigned, hex, binary,
and text. A 16/32/64-bit display-mode dropdown masks the result to the
chosen width before formatting it.

WinHexCalc has two graphical front ends sharing one evaluator core:

- **Windows** — a Win32 GUI (`hexcalc.exe`), DPI-aware, with an
  "Always on Top" checkbox.
- **Linux/Wayland** — a native Wayland GUI (`waylandcalc`) built on the
  bundled `wlgui` widget library, with selectable output text.

Pre-built Windows binaries are published on the
[GitHub Releases page](https://github.com/azlan/WinHexCalc/releases).

## Expressions

All arithmetic is integer arithmetic on signed 64-bit values (`int64_t`);
there are no fractions. Division truncates toward zero (`7/2` is `3`).

### Number literals

| Form               | Examples              | Value                     |
| ------------------ | --------------------- | ------------------------- |
| Decimal            | `1234`                | 1234                      |
| Hexadecimal        | `0x2Aa1`, `0X2Aa1`, `2Aa1h`, `FFH` | 10913 (`FFH` is 255) |
| Binary             | `0b1010`, `1010b`     | 10                        |
| Octal              | `017`                 | 15                        |
| ASCII word         | `ABCD`                | 1145258561 (`0x44434241`) |

Notes on the forms:

- The binary prefix/suffix is lowercase `b` only (`0B101` and `101B`
  are errors); the hex prefix and suffix accept either case.
- An ASCII word is up to 8 letters packed into a 64-bit value with the
  first letter in the low byte, so `AB` is `0x4241` (16961) and reads
  back as `AB` in the String view.
- Only the space character is skipped between tokens; tabs are invalid.

### Operators

From tightest to loosest binding:

| Operators | Meaning                                       |
| --------- | --------------------------------------------- |
| `+` `-` (prefix) | unary plus/minus                        |
| `*` `/`   | multiply, integer divide                      |
| `+` `-`   | add, subtract                                 |
| `&` `^` `\|` | bitwise AND, XOR, OR — *one shared level* |

Parentheses group as usual, and all binary operators are
left-associative. Note that `^` is bitwise XOR, not exponentiation, and
that `&`, `^`, and `|` share a single precedence level (unlike C), so
`4|1&2` evaluates left to right as `(4|1)&2`.

### Examples

| Expression           | Result |
| -------------------- | ------ |
| `1+2*3`              | 7      |
| `0x2Aa1 + 2`         | 10915  |
| `0101b^ah`           | 15     |
| `011 & 12`           | 8      |
| `5*(4+4+1)`          | 45     |
| `-(2+1)*4`           | -12    |
| `AB`                 | 16961  |

Invalid input — unbalanced parentheses, an unexpected or trailing
character, an empty expression, or division by zero — is an error. The
Wayland and CLI front ends report it as e.g.
`Error: division by zero at /0`, where the text after `at` is the
unparsed remainder starting at the error. (The Windows front end does
not check for errors; it formats whatever value the evaluator returns,
so an error can look like an ordinary, often zero, result.)

## Display modes

The display-mode dropdown (16-bit, 32-bit, or 64-bit; default 64-bit)
masks the evaluated result to that width and reinterprets it. Each
view is shown for the masked value:

- **Signed** — sign-extended at the chosen width (e.g. `-1` in 16-bit
  mode is an unsigned 65535, hex `0xFFFF`, signed `-1`).
- **Unsigned** — the masked value.
- **Hex** — zero-padded to 4, 8, or 16 digits.
- **Binary** — grouped in 8-bit bytes separated by `-`; in 64-bit mode
  it wraps onto two rows of 32 bits.
- **String** — the value's bytes, least significant first, with `.`
  for non-printable bytes (2, 4, or 8 characters).

For example, `AB` in 64-bit mode:

```
 Signed  : 16961

 Unsigned: 16961

 Hex     : 0x0000000000004241

 Binary  : 00000000-00000000-00000000-00000000
           00000000-00000000-01000010-01000001

 String  : AB......
```

## Front ends

### Windows (`src/win/winmain.cpp`)

A Win32 GUI. Results update live as the input is edited or the display
mode changes. The window is DPI-aware (per-monitor, with fallbacks for
older Windows): layout constants and fonts scale with the window's DPI
and are refreshed on `WM_DPICHANGED`. The "Always on Top" checkbox
toggles `HWND_TOPMOST`.

### Linux/Wayland (`src/linux/waylandmain.cpp`)

![WinHexCalc evaluating `ABCD + 1`, showing the signed,
unsigned, hex, binary, and string views in 64-bit mode](assets/wayland-screenshot.png)

A Wayland-native GUI built on `wlgui/` (see below). Results update
live, errors are reported inline, and the output text can be selected
by dragging and copied with Ctrl+C or the right-click Copy menu;
Ctrl+V pastes into the input. Keyboard input honours the compositor's
keymap (via libxkbcommon), and rendering is scaled for HiDPI outputs.

The title bar uses server-side decoration when the compositor offers
it (e.g. KWin) and otherwise falls back to a client-side title bar.
"Always on Top" works on KWin through the
`plasma-window-management` protocol; Wayland has no portable
keep-above request for `xdg_toplevel`, so the checkbox is a no-op on
compositors without that global.

If keyboard input is wrong on your compositor, the evdev keycode
offset (default `8`, needed for KWin, which sends raw evdev keycodes)
can be overridden with the environment variable
`WINHEXCALC_KEYCODE_OFFSET` (0–8; use `0` for compositors that already
follow the specification).

## Building

### Windows with Visual Studio

Open `hexcalc.sln` and build the **Debug|Win32** or **Release|Win32**
configuration. The project files target the `v140` (Debug) and
`v140_xp` (Release) toolsets, so a current Visual Studio may ask to
retarget the project. Debug builds define `_DEBUG`, which runs the
built-in test suite (`testHexCalc()`) at startup and attaches a
console; Release builds do neither.

### Windows with MinGW-w64

From a shell with MinGW-w64 installed:

```sh
make CC=x86_64-w64-mingw32-g++
```

This produces `hexcalc.exe`, which can also be run under Wine. The
compiler must be passed on the `make` command line — the Makefile
hardcodes `CC=g++`, so an environment assignment such as
`CC=... make` is ignored (and a plain `make` on Linux fails on
`windows.h`). `DEBUG=yes` only changes compiler/linker flags; it does
not define `_DEBUG` or enable the startup tests.

### Linux/Wayland

Requires `wayland-client`, `wayland-protocols`, `cairo`, and
`xkbcommon` (found via `pkg-config`), plus `wayland-scanner`:

```sh
make linux        # alias: make wayland
./waylandcalc
```

Protocol code for xdg-shell, xdg-decoration, and the vendored KDE
plasma-window-management protocol is generated into `obj/linux/`, and
the widget library is archived as `obj/linux/libwlgui.a`.
`make clean` removes `obj/`; `make cleanall` also removes the built
binaries.

## Tests and the CLI front end

There is no test target in the build files. The evaluator tests live
in `src/core/test.cpp` and run automatically in the CLI REPL
(`src/cli/main.cpp`, which is part of no build file) and in Windows
Debug builds. To run them on Linux:

```sh
g++ -Isrc/core -include cstring src/cli/main.cpp src/core/hexcalc.cpp src/core/test.cpp -o /tmp/hexcalc-cli
/tmp/hexcalc-cli </dev/null
```

The suite is assert-based: if the process exits without aborting, the
tests passed. Run without the redirect for an interactive REPL —
enter an expression per line and an empty line to exit (end redirected
input with a blank line; EOF after a non-empty line is not handled).

## Project layout

```
src/core/     hexcalc.h/.cpp — the evaluator; test.h/.cpp — its tests
src/win/      winmain.cpp — Windows (Win32) front end
src/linux/    waylandmain.cpp — Wayland calculator front end
src/cli/      main.cpp — console REPL (not in any build file)
wlgui/        Wayland widget library (C API in wlgui.h)
Makefile      MinGW (Windows) and Linux/Wayland builds
hexcalc.sln   Visual Studio solution (.vcxproj, plus legacy .vcproj)
```

### Core evaluator

`Evaluate::Eval(char*)` in `src/core/hexcalc.cpp` is a hand-written
Pratt/top-down-operator-precedence parser with a character-level token
scanner — no parser libraries or regex. It returns an `int64_t`; call
`GetErr()` for an `EvalError` (`EvalError::NoError`, `EvalError::Parenthesis`,
`EvalError::InvalidCharacter`, `EvalError::DivideByZero`) and `GetErrPos()` for a
pointer into the input buffer at the failure point. Only the last
error encountered is reported.

The Wayland front end stays free of Wayland/libxkbcommon/clipboard
details; all of that lives in `wlgui/`, a small immediate-mode widget
library (C++ behind a C API) that owns the `wl_display`/xdg-shell
plumbing, `wl_shm` + Cairo buffers, keyboard and pointer input, and
the clipboard. When adding a `.cpp`, shared code goes in `src/core/`,
Windows-only code in `src/win/`, and Linux-only code in `src/linux/`;
update the Makefile object lists and the Visual Studio project files
accordingly.

## License

MIT — see [LICENSE](LICENSE) (Copyright © 2016 Azlan Mukhtar). The
vendored `wlgui/protocols/plasma-window-management.xml` is KDE
protocol XML under LGPL-2.1-or-later, as noted in that file.
