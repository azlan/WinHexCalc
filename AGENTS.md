# AGENTS.md

## Entrypoints
- `hexcalc.cpp` / `hexcalc.h` are the core: `Evaluate::Eval(char*)` recursive-descent parser. Everything else is a front end or tests.
- `winmain.cpp` is the actual app (Win32 GUI, `WinMain`). `main.cpp` is a console REPL that is in **no build file** (Makefile, .vcproj, .vcxproj) — edits there are not compiled by normal builds.
- When adding a `.cpp`, update both the Makefile (`SRC`/`OBJ`) and `hexcalc.vcxproj` (and legacy `hexcalc.vcproj`) `ClCompile` lists.

## Build / test
- MSVC: open `hexcalc.sln`, build Debug|Win32 or Release|Win32 (v140 / v140_xp toolsets). Debug defines `_DEBUG`, runs `testHexCalc()` at GUI startup, and attaches a console via pragma; Release runs neither.
- MinGW: `make CC=x86_64-w64-mingw32-g++`. The Makefile hardcodes `CC=g++`, so `CC=... make` is ignored; plain `make` fails on Linux (`windows.h`). `DEBUG=yes` only changes flags — it does not define `_DEBUG` or run tests.
- On this machine the MinGW build is broken by legacy source/toolchain drift: `#include <commctrl.h >` (trailing space), `int64_t` without `<cstdint>`, `strcmp` without `<cstring>`, then a MinGW 16 link error for `std::__cxx11::basic_string`. Don't treat these as transient unless asked to modernize.
- Linux test run (no test target exists): `g++ -I. -include cstring main.cpp hexcalc.cpp test.cpp -o /tmp/hexcalc-cli && /tmp/hexcalc-cli </dev/null`. `main.cpp` calls `testHexCalc()` unconditionally; no abort/assert failure means the suite passed.

## Evaluator / test quirks
- Integer-only (`int64_t`): decimal, `0xNN` / `NNh`, `0bN` / `Nb`, octal `0NNN`, `+ - * / ^ & |`, parentheses. Fractional tests in `test.cpp` are commented out deliberately.
- `Eval(char*)` advances the input pointer and returns 0 on error; callers must pass a mutable buffer and check `GetErr()` / `GetErrPos()`. Only the last error in an expression is reported (documented in `test.cpp`).
- `ParseNumber` prints the matched octal token to stdout (`hexcalc.cpp:203`); the assert suite ignores stdout, so don't mistake it for expected test output.
- `test.cpp` relies on a GCC `-Wwrite-strings` pragma to pass string literals to `Eval(char*)`; MSVC relies on `_CRT_SECURE_NO_WARNINGS`.
