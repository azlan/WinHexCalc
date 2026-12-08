#ifndef HEXCALC_H
#define HEXCALC_H

#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <cstdint>

// Error codes
enum EXPR_EVAL_ERR {
	EEE_NO_ERROR = 0,
	EEE_PARENTHESIS = 1,
	EEE_WRONG_CHAR = 2,
	EEE_DIVIDE_BY_ZERO = 3
};

class Evaluate{
private:
	struct Token {
		enum Kind { END, VALUE, OP, LPAREN, RPAREN, INVALID } kind;
		char op;
		char* start;
		char* end;
		int64_t value;
	};

	EXPR_EVAL_ERR _err;
	char* _err_pos;
	int _paren_count;
	char* _pos;
	Token _cur;

	static Token scanNumber(char* start);
	void nextToken();
	int64_t parsePrefix();
	int64_t parseExpr(int minBp);
	static int bindingPower(const Token& token);
	int64_t apply(const Token& op, int64_t lhs, int64_t rhs);
	void setError(EXPR_EVAL_ERR err, char* pos);

public:

	int64_t Eval(char* expr);

	EXPR_EVAL_ERR GetErr() {
		return _err;
	}
	char* GetErrPos() {
		return _err_pos;
	}



};


#endif
