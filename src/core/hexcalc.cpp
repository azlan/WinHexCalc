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

#include "hexcalc.h"

namespace {

// Operator precedence: a higher number means "do this first".
//   2 + 3 * 4  is  2 + (3 * 4), because * (30) beats + (20).
// Bitwise operators intentionally share one level, and a leading
// + or - sign binds tighter than everything else.
const int kBitwisePrecedence = 10;       // | ^ &
const int kAddSubtractPrecedence = 20;   // + -
const int kMultiplyDividePrecedence = 30; // * /
const int kUnaryPrecedence = 40;         // leading + and -

bool isDigit(char c) {
	return c >= '0' && c <= '9';
}

bool isHexDigit(char c) {
	return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool isBinaryDigit(char c) {
	return c == '0' || c == '1';
}

bool isOctalDigit(char c) {
	return c >= '0' && c <= '7';
}

bool isLetter(char c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

// Callers check isHexDigit(c) first, so c is known to be 0-9, a-f or A-F.
int hexDigitValue(char c) {
	if (isDigit(c))
		return c - '0';
	if (c >= 'a')
		return c - 'a' + 10;
	return c - 'A' + 10;
}

bool isOperatorCharacter(char c) {
	return c == '|' || c == '^' || c == '&' || c == '+' || c == '-' || c == '*' || c == '/';
}

} // namespace

// Read one number starting at tokenBegin. The forms are tried in this
// order, and the first one that matches wins:
//   0xFF   hexadecimal, written with a 0x prefix (0XFF works too)
//   FFh    hexadecimal, written with an h suffix (FFH works too)
//   0b101  binary, with a 0b prefix (lower-case b only)
//   101b   binary, with a b suffix (lower-case b only)
//   017    octal: a leading 0 followed by digits 0-7
//   17     decimal
//   AB     up to 8 letters packed into an integer: 'A' sits in the
//          lowest byte, 'B' in the next byte up, and so on
// Anything else is reported as one INVALID_CHARACTER token.
Evaluate::Token Evaluate::scanNumberToken(char* tokenBegin)
{
	char* cursor = tokenBegin;
	uint64_t value = 0;

	// 0xFF
	if (cursor[0] == '0' && (cursor[1] == 'x' || cursor[1] == 'X') && isHexDigit(cursor[2])) {
		cursor += 2;
		do {
			value = value * 16 + hexDigitValue(*cursor);
			++cursor;
		} while (isHexDigit(*cursor));
		return { Token::NUMBER, 0, tokenBegin, cursor, static_cast<int64_t>(value) };
	}

	// FFh
	char* endOfHexDigits = cursor;
	while (isHexDigit(*endOfHexDigits))
		++endOfHexDigits;
	if (endOfHexDigits != cursor && (*endOfHexDigits == 'h' || *endOfHexDigits == 'H')) {
		for (char* digit = cursor; digit != endOfHexDigits; ++digit)
			value = value * 16 + hexDigitValue(*digit);
		return { Token::NUMBER, 0, tokenBegin, endOfHexDigits + 1, static_cast<int64_t>(value) };
	}

	// 0b101
	if (cursor[0] == '0' && cursor[1] == 'b' && isBinaryDigit(cursor[2])) {
		cursor += 2;
		do {
			value = value * 2 + (*cursor - '0');
			++cursor;
		} while (isBinaryDigit(*cursor));
		return { Token::NUMBER, 0, tokenBegin, cursor, static_cast<int64_t>(value) };
	}

	// 101b
	char* endOfBinaryDigits = cursor;
	while (isBinaryDigit(*endOfBinaryDigits))
		++endOfBinaryDigits;
	if (endOfBinaryDigits != cursor && *endOfBinaryDigits == 'b') {
		for (char* digit = cursor; digit != endOfBinaryDigits; ++digit)
			value = value * 2 + (*digit - '0');
		return { Token::NUMBER, 0, tokenBegin, endOfBinaryDigits + 1, static_cast<int64_t>(value) };
	}

	// 017 (a lone "0", or "08", falls through and is read as decimal below)
	if (cursor[0] == '0' && isOctalDigit(cursor[1])) {
		++cursor;
		do {
			value = value * 8 + (*cursor - '0');
			++cursor;
		} while (isOctalDigit(*cursor));
		return { Token::NUMBER, 0, tokenBegin, cursor, static_cast<int64_t>(value) };
	}

	// 17
	if (isDigit(*cursor)) {
		do {
			value = value * 10 + (*cursor - '0');
			++cursor;
		} while (isDigit(*cursor));
		return { Token::NUMBER, 0, tokenBegin, cursor, static_cast<int64_t>(value) };
	}

	// AB
	if (isLetter(*cursor)) {
		int byteShift = 0;
		while (isLetter(*cursor) && byteShift < 64) {
			value |= static_cast<uint64_t>(static_cast<unsigned char>(*cursor)) << byteShift;
			++cursor;
			byteShift += 8;
		}
		return { Token::NUMBER, 0, tokenBegin, cursor, static_cast<int64_t>(value) };
	}

	return { Token::INVALID_CHARACTER, 0, tokenBegin, tokenBegin + 1, 0 };
}

// Move to the next token and store it in _currentToken.
void Evaluate::readNextToken()
{
	// Only plain spaces are skipped, not tabs or newlines.
	while (*_scanPosition == ' ')
		++_scanPosition;

	char* tokenBegin = _scanPosition;
	char currentChar = *tokenBegin;

	if (currentChar == '\0') {
		_currentToken = { Token::END_OF_INPUT, 0, tokenBegin, tokenBegin, 0 };
	} else if (currentChar == '(' || currentChar == ')') {
		_currentToken = { currentChar == '(' ? Token::LEFT_PARENTHESIS : Token::RIGHT_PARENTHESIS, 0, tokenBegin, tokenBegin + 1, 0 };
		_scanPosition = tokenBegin + 1;
	} else if (isOperatorCharacter(currentChar)) {
		_currentToken = { Token::OPERATOR, currentChar, tokenBegin, tokenBegin + 1, 0 };
		_scanPosition = tokenBegin + 1;
	} else {
		_currentToken = scanNumberToken(tokenBegin);
		_scanPosition = _currentToken.end;
	}
}

// How strongly does this operator grab its surroundings? 0 means
// "not an operator", so the expression loop below stops on it.
int Evaluate::operatorPrecedence(const Token& token)
{
	if (token.kind != Token::OPERATOR)
		return 0;

	switch (token.operatorChar) {
	case '|':
	case '^':
	case '&':
		return kBitwisePrecedence;
	case '+':
	case '-':
		return kAddSubtractPrecedence;
	case '*':
	case '/':
		return kMultiplyDividePrecedence;
	}
	return 0;
}

// Remember an error. Only the most recent one is kept: a later
// problem replaces an earlier one.
void Evaluate::recordError(EXPR_EVAL_ERR error, char* position)
{
	_error = error;
	_errorPosition = position;
}

// Work out leftValue <operator> rightValue.
int64_t Evaluate::applyOperator(const Token& operatorToken, int64_t leftValue, int64_t rightValue)
{
	switch (operatorToken.operatorChar) {
	case '|': return leftValue | rightValue;
	case '^': return leftValue ^ rightValue;
	case '&': return leftValue & rightValue;
	case '+': return leftValue + rightValue;
	case '-': return leftValue - rightValue;
	case '*': return leftValue * rightValue;
	case '/':
		if (rightValue == 0) {
			recordError(EEE_DIVIDE_BY_ZERO, operatorToken.begin);
			return 0;
		}
		return leftValue / rightValue;
	}
	return leftValue; // an operator we do not know: leave the value unchanged
}

// Read one value: a number, a parenthesised expression, or a value
// with a leading + or - sign.
int64_t Evaluate::parseValue()
{
	Token startingToken = _currentToken;

	switch (startingToken.kind) {
	case Token::NUMBER:
		readNextToken();
		return startingToken.numberValue;

	case Token::LEFT_PARENTHESIS:
		readNextToken();
		++_unclosedParenthesisCount;
		{
			int64_t value = parseExpression(0);
			if (_currentToken.kind == Token::RIGHT_PARENTHESIS) {
				readNextToken();
				--_unclosedParenthesisCount;
			} else {
				recordError(EEE_PARENTHESIS, _currentToken.begin);
			}
			return value;
		}

	case Token::OPERATOR:
		if (startingToken.operatorChar == '+' || startingToken.operatorChar == '-') {
			readNextToken();
			// A signed value applies its sign before any * or / around it.
			int64_t value = parseExpression(kUnaryPrecedence);
			return startingToken.operatorChar == '-' ? -value : value;
		}
		// An operator such as * with no value on its left. Report it,
		// but leave the token in place: parseExpression() will pick it
		// up and treat the missing left value as 0 (e.g. "*2" is 0 * 2).
		recordError(EEE_WRONG_CHAR, startingToken.begin);
		return 0;

	case Token::INVALID_CHARACTER:
	case Token::RIGHT_PARENTHESIS:
	case Token::END_OF_INPUT:
		recordError(EEE_WRONG_CHAR, startingToken.begin);
		return 0;
	}

	return 0;
}

// Read a value, then keep applying operators while they are strong
// enough. minimumPrecedence says how strong an operator must be to
// be taken here; 0 (used at the top level and inside parentheses)
// accepts every operator. Requiring an operator to beat, rather than
// match, the limit makes equal-strength operators group left to
// right: 10 - 3 - 2 is (10 - 3) - 2.
int64_t Evaluate::parseExpression(int minimumPrecedence)
{
	int64_t leftValue = parseValue();
	bool encounteredDivisionByZero = false;

	for (;;) {
		int currentPrecedence = operatorPrecedence(_currentToken);
		if (currentPrecedence <= minimumPrecedence)
			break;
		// After a division by zero, stop taking * and / here and let
		// the caller report them (this preserves the error positions
		// the original parser produced for such expressions).
		if (encounteredDivisionByZero && currentPrecedence >= kMultiplyDividePrecedence)
			break;

		Token operatorToken = _currentToken;
		readNextToken();
		int64_t rightValue = parseExpression(currentPrecedence);
		leftValue = applyOperator(operatorToken, leftValue, rightValue);
		if (operatorToken.operatorChar == '/' && rightValue == 0)
			encounteredDivisionByZero = true;
	}

	return leftValue;
}

int64_t Evaluate::Eval(char* expr)
{
	_unclosedParenthesisCount = 0;
	_error = EEE_NO_ERROR;
	_errorPosition = nullptr;
	_scanPosition = expr;
	readNextToken();

	int64_t result = parseExpression(0);

	if (_unclosedParenthesisCount != 0 || _currentToken.kind == Token::RIGHT_PARENTHESIS) {
		recordError(EEE_PARENTHESIS, _currentToken.begin);
		return 0;
	}
	if (_currentToken.kind != Token::END_OF_INPUT) {
		recordError(EEE_WRONG_CHAR, _currentToken.begin);
		return 0;
	}

	return result;
}
