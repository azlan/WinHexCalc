#ifndef HEXCALC_H
#define HEXCALC_H

#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <cstdint>

// Release version, shown in both front ends' title bars. Bump
// this (only here) when releasing; see "Releasing" in AGENTS.md.
// Titles are built by string-literal concatenation, e.g.
// "WinHexCalc " WINHEXCALC_VERSION " - https://..." .
#define WINHEXCALC_VERSION "v0.5"

// Error codes. After Eval() finishes, GetErr() returns one of these
// (EvalError::NoError when the expression was fine). The numeric
// values are also used to index the front ends' message tables,
// so keep them (and their order) unchanged.
enum class EvalError {
	NoError = 0,
	Parenthesis = 1,       // unmatched or mismatched parentheses
	InvalidCharacter = 2,  // unexpected character/operator, trailing junk, empty input
	DivideByZero = 3
};

// A tiny expression calculator. Its one public operation is Eval():
//
//   Evaluate eval;
//   char text[] = "0x10 + 2 * 3";
//   int64_t result = eval.Eval(text);   // 22
//   if (eval.GetErr() != EvalError::NoError) { /* see GetErrPos() for where */ }
//
// Accepted numbers: decimal (17), hexadecimal (0x1F or 1Fh), binary
// (0b101 or 101b), octal (017), and words of up to 8 letters packed
// into an integer (AB). Operators: + - * / and bitwise | ^ &. Parentheses
// group sub-expressions. All arithmetic is 64-bit integer arithmetic.
class Evaluate {
private:
	// One piece of the expression text: a number, an operator, a
	// parenthesis, the end of the text, or one invalid character.
	// begin/end point into the caller's buffer (they are not copies),
	// so that buffer must stay put while Eval() is running.
	struct Token {
		enum Kind {
			END_OF_INPUT,
			NUMBER,
			OPERATOR,
			LEFT_PARENTHESIS,
			RIGHT_PARENTHESIS,
			INVALID_CHARACTER
		} kind;
		char operatorChar;  // the operator itself, e.g. '+'; only for OPERATOR tokens
		char* begin;        // first character of this token
		char* end;          // one past the last character of this token
		int64_t numberValue; // the number itself; only for NUMBER tokens
	};

	EvalError _error;             // most recent error (see recordError)
	char* _errorPosition;             // where _error happened, or nullptr if none
	int _unclosedParenthesisCount;    // '(' seen so far minus matching ')'
	char* _scanPosition;              // next character not yet turned into a token
	Token _currentToken;              // the token the parser is looking at

	static Token scanNumberToken(char* tokenBegin);
	void readNextToken();
	int64_t parseValue();
	int64_t parseExpression(int minimumPrecedence);
	static int operatorPrecedence(const Token& token);
	int64_t applyOperator(const Token& operatorToken, int64_t leftValue, int64_t rightValue);
	void recordError(EvalError error, char* position);

public:
	// Evaluate a whole expression and return its integer value.
	// Returns 0 if the text has leftover junk or unmatched parentheses.
	// (A division by zero also produces 0 for that operation; check
	// GetErr() to tell these cases apart.)
	int64_t Eval(char* expr);

	EvalError GetErr() {
		return _error;
	}
	char* GetErrPos() {
		return _errorPosition;
	}
};

#endif
