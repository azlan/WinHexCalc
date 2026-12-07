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

// Based on the expression evaluator by Peter Kankowski, 2007.
// http://www.strchr.com/expression_evaluator

#include "hexcalc.h"

namespace {

bool isDigit(char c) {
	return c >= '0' && c <= '9';
}

bool isHexDigit(char c) {
	return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool isBinDigit(char c) {
	return c == '0' || c == '1';
}

bool isOctDigit(char c) {
	return c >= '0' && c <= '7';
}

bool isLetter(char c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

int hexDigitValue(char c) {
	if (isDigit(c))
		return c - '0';
	if (c >= 'a')
		return c - 'a' + 10;
	return c - 'A' + 10;
}

bool isOperator(char c) {
	return c == '|' || c == '^' || c == '&' || c == '+' || c == '-' || c == '*' || c == '/';
}

} // namespace

// Hand-scanned number forms, in the same order of precedence as the old regex-based parser:
// 0xNN, NNh, 0bNN, NNb, 0NNN, decimal, and up to 8 ASCII letters packed as a 64-bit word.
Evaluate::Token Evaluate::scanNumber(char* start)
{
	char* p = start;
	uint64_t value = 0;

	if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && isHexDigit(p[2])) {
		p += 2;
		do {
			value = value * 16 + hexDigitValue(*p);
			++p;
		} while (isHexDigit(*p));
		return { Token::VALUE, 0, start, p, static_cast<int64_t>(value) };
	}

	char* hexEnd = p;
	while (isHexDigit(*hexEnd))
		++hexEnd;
	if (hexEnd != p && (*hexEnd == 'h' || *hexEnd == 'H')) {
		for (char* q = p; q != hexEnd; ++q)
			value = value * 16 + hexDigitValue(*q);
		return { Token::VALUE, 0, start, hexEnd + 1, static_cast<int64_t>(value) };
	}

	if (p[0] == '0' && p[1] == 'b' && isBinDigit(p[2])) {
		p += 2;
		do {
			value = value * 2 + (*p - '0');
			++p;
		} while (isBinDigit(*p));
		return { Token::VALUE, 0, start, p, static_cast<int64_t>(value) };
	}

	char* binEnd = p;
	while (isBinDigit(*binEnd))
		++binEnd;
	if (binEnd != p && *binEnd == 'b') {
		for (char* q = p; q != binEnd; ++q)
			value = value * 2 + (*q - '0');
		return { Token::VALUE, 0, start, binEnd + 1, static_cast<int64_t>(value) };
	}

	if (p[0] == '0' && isOctDigit(p[1])) {
		++p;
		do {
			value = value * 8 + (*p - '0');
			++p;
		} while (isOctDigit(*p));
		return { Token::VALUE, 0, start, p, static_cast<int64_t>(value) };
	}

	if (isDigit(*p)) {
		do {
			value = value * 10 + (*p - '0');
			++p;
		} while (isDigit(*p));
		return { Token::VALUE, 0, start, p, static_cast<int64_t>(value) };
	}

	if (isLetter(*p)) {
		int shift = 0;
		while (isLetter(*p) && shift < 64) {
			value |= static_cast<uint64_t>(static_cast<unsigned char>(*p)) << shift;
			++p;
			shift += 8;
		}
		return { Token::VALUE, 0, start, p, static_cast<int64_t>(value) };
	}

	return { Token::INVALID, 0, start, start + 1, 0 };
}

void Evaluate::nextToken()
{
	// The original parser only skipped spaces, not other whitespace.
	while (*_pos == ' ')
		++_pos;

	char* start = _pos;
	char c = *start;

	if (c == '\0') {
		_cur = { Token::END, 0, start, start, 0 };
	} else if (c == '(' || c == ')') {
		_cur = { c == '(' ? Token::LPAREN : Token::RPAREN, 0, start, start + 1, 0 };
		_pos = start + 1;
	} else if (isOperator(c)) {
		_cur = { Token::OP, c, start, start + 1, 0 };
		_pos = start + 1;
	} else {
		_cur = scanNumber(start);
		_pos = _cur.end;
	}
}

int Evaluate::bindingPower(const Token& token)
{
	if (token.kind != Token::OP)
		return 0;

	// Bitwise operators share one precedence level, as in the original parser.
	switch (token.op) {
	case '|':
	case '^':
	case '&':
		return 10;
	case '+':
	case '-':
		return 20;
	case '*':
	case '/':
		return 30;
	}
	return 0;
}

void Evaluate::setError(EXPR_EVAL_ERR err, char* pos)
{
	// Like the old parser, a later error replaces an earlier one.
	_err = err;
	_err_pos = pos;
}

int64_t Evaluate::apply(const Token& op, int64_t lhs, int64_t rhs)
{
	switch (op.op) {
	case '|': return lhs | rhs;
	case '^': return lhs ^ rhs;
	case '&': return lhs & rhs;
	case '+': return lhs + rhs;
	case '-': return lhs - rhs;
	case '*': return lhs * rhs;
	case '/':
		if (rhs == 0) {
			setError(EEE_DIVIDE_BY_ZERO, op.start);
			return 0;
		}
		return lhs / rhs;
	}
	return lhs;
}

// Null denotation: prefix operators, parentheses, and values.
int64_t Evaluate::nud()
{
	Token token = _cur;

	switch (token.kind) {
	case Token::VALUE:
		nextToken();
		return token.value;

	case Token::LPAREN:
		nextToken();
		++_paren_count;
		{
			int64_t value = parseExpr(0);
			if (_cur.kind == Token::RPAREN) {
				nextToken();
				--_paren_count;
			} else {
				setError(EEE_PARENTHESIS, _cur.start);
			}
			return value;
		}

	case Token::OP:
		if (token.op == '+' || token.op == '-') {
			nextToken();
			int64_t value = parseExpr(40); // unary binds tighter than * and /
			return token.op == '-' ? -value : value;
		}
		// An infix-only operator in prefix position records the error but leaves
		// the token in place, so the infix loop consumes it as 0 op rhs.
		setError(EEE_WRONG_CHAR, token.start);
		return 0;

	case Token::INVALID:
	case Token::RPAREN:
	case Token::END:
		setError(EEE_WRONG_CHAR, token.start);
		return 0;
	}

	return 0;
}

// Pratt / top-down operator precedence parsing loop.
int64_t Evaluate::parseExpr(int minBp)
{
	int64_t left = nud();
	bool divByZero = false;

	for (;;) {
		int lbp = bindingPower(_cur);
		if (lbp <= minBp)
			break;
		// The old parser returned from its factor level on division by zero,
		// leaving any remaining * and / for the top level to flag as errors.
		if (divByZero && lbp >= 30)
			break;

		Token op = _cur;
		nextToken();
		int64_t right = parseExpr(lbp); // left-associative
		left = apply(op, left, right);
		if (op.op == '/' && right == 0)
			divByZero = true;
	}

	return left;
}

int64_t Evaluate::Eval(char* expr)
{
	_paren_count = 0;
	_err = EEE_NO_ERROR;
	_err_pos = nullptr;
	_pos = expr;
	nextToken();

	int64_t result = parseExpr(0);

	if (_paren_count != 0 || _cur.kind == Token::RPAREN) {
		setError(EEE_PARENTHESIS, _cur.start);
		return 0;
	}
	if (_cur.kind != Token::END) {
		setError(EEE_WRONG_CHAR, _cur.start);
		return 0;
	}

	return result;
}
