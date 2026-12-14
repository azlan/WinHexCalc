/*
WinHexCalc

Copyright (C) 2016 Azlan Mukhtar

Permission is hereby granted, free of charge, to any person
obtaining a copy of this software and associated documentation
files (the "Software"), to deal in the Software without
restriction, including without limitation the rights to use,
copy, modify, merge, publish, distribute, sublicense, and/or
sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following
conditions:
The above copyright notice and this permission notice shall be
included in all copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
OTHER DEALINGS IN THE SOFTWARE.
*/

#include "outputformat.h"

#include <cstdio>

namespace {

// A mask with only the low `bits` bits set, e.g. 0xFFFF for 16 bits.
uint64_t maskForBitWidth(int bits) {
	return bits == 64 ? ~0ull : ((1ull << bits) - 1);
}

// Read a masked value back as a signed number of the same width:
// its top bit becomes the sign bit, so 0xFFFF at 16 bits is -1,
// not 65535. Shorter widths are sign-extended with 1 bits on top.
int64_t signExtendedResult(uint64_t maskedResult, int bits) {
	if (bits < 64 && (maskedResult & (1ull << (bits - 1))))
		return static_cast<int64_t>(maskedResult | ~maskForBitWidth(bits));
	return static_cast<int64_t>(maskedResult);
}

// Write the value's bits into out, most significant digit first,
// with a '-' between each group of 8 bits: 0x4241 at 16 bits is
// written as "0100-0010-0100-0001". out must hold bits + bits/8 bytes.
void binaryDigits(uint64_t value, int bits, char* out) {
	int pos = 0;
	for (int bit = bits - 1; bit >= 0; --bit) {
		if (bit != bits - 1 && (bits - 1 - bit) % 8 == 0)
			out[pos++] = '-';
		out[pos++] = ((value >> bit) & 1) ? '1' : '0';
	}
	out[pos] = 0;
}

} // namespace

void formatResult(int64_t result, int bits, const char* lineEnding, char* out, std::size_t outSize) {
	// Keep only the low `bits` bits of the result.
	uint64_t unsignedResult = static_cast<uint64_t>(result) & maskForBitWidth(bits);
	int64_t signedResult = signExtendedResult(unsignedResult, bits);

	// The value's bytes as text, lowest byte first, always bits/8
	// characters long. A byte that is a printable ASCII character
	// (32-126) shows as itself; every other byte shows as '.'. So
	// 0x4241 reads as "AB" at 16 bits, and 0x00FF reads as "...."
	// at 32 bits (0xFF, 0x00, 0x00, 0x00).
	char text[9] = {};
	for (int i = 0; i < bits / 8; ++i) {
		unsigned char byte = static_cast<unsigned char>((unsignedResult >> (i * 8)) & 0xff);
		text[i] = (byte >= 32 && byte < 127) ? static_cast<char>(byte) : '.';
	}

	// Binary view. At 64 bits it is shown as two lines of 32 bits,
	// the second line aligned under the first.
	char binaryBlock[256];
	if (bits == 64) {
		char highBits[80];
		char lowBits[80];
		binaryDigits(unsignedResult >> 32, 32, highBits);
		binaryDigits(unsignedResult & 0xffffffffull, 32, lowBits);
		std::snprintf(binaryBlock, sizeof(binaryBlock), " Binary  : %s%s           %s", highBits, lineEnding, lowBits);
	} else {
		char binaryOutput[128];
		binaryDigits(unsignedResult, bits, binaryOutput);
		std::snprintf(binaryBlock, sizeof(binaryBlock), " Binary  : %s", binaryOutput);
	}

	// Put the five views together, separated by blank lines. The hex
	// view is zero-padded: each hex digit is 4 bits, so 16 bits needs
	// 4 digits (0x4241), 32 bits needs 8, and 64 bits needs 16.
	std::snprintf(out, outSize,
		" Signed  : %lld%s"
		"%s"
		" Unsigned: %llu%s"
		"%s"
		" Hex     : 0x%0*llX%s"
		"%s"
		"%s%s"
		"%s"
		" String  : %s",
		static_cast<long long>(signedResult), lineEnding,
		lineEnding,
		static_cast<unsigned long long>(unsignedResult), lineEnding,
		lineEnding,
		bits / 4, static_cast<unsigned long long>(unsignedResult), lineEnding,
		lineEnding,
		binaryBlock, lineEnding,
		lineEnding,
		text);
}
