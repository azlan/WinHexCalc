#ifndef OUTPUTFORMAT_H
#define OUTPUTFORMAT_H

#include <cstddef>
#include <cstdint>

// Turn an already-evaluated result into the block both front ends show
// in their output area. For example, 16961 at 16-bit width becomes:
//
//  Signed  : 16961
//
//  Unsigned: 16961
//
//  Hex     : 0x4241
//
//  Binary  : 0100-0010-0100-0001
//
//  String  : AB
//
// bits is the display width chosen by the user: 16, 32 or 64. The
// result is masked down to that width first, so -1 at 16 bits is
// shown as unsigned 65535, hex 0xFFFF, and signed -1 again.
// lineEnding is inserted between lines: "\n" for the Wayland text
// view, "\r\n" for the Windows edit control, which needs CRLF.
// The text is written, NUL-terminated, into out (whose size in bytes
// is outSize); 512 bytes is plenty for every width.
void formatResult(int64_t result, int bits, const char* lineEnding, char* out, std::size_t outSize);

#endif
