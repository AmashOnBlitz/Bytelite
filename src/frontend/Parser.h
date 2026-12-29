#ifndef PARSER_H
#define PARSER_H

#include <string>
#include <vector>
#include "Token.h"
#include "Ast.h"
#include <memory>

struct ParseError
{
	int line;
	int column;
	std::string msg;
};

class Parser {
public:
	Parser(const std::vector<Token>& Tokens, std::string file = "");
	ExpressionPointer ParseExpression();
	std::vector<StatementPointer> ParseProgram();
	const std::vector<ParseError>& Errors();

private:
	const Token& Current() const;
	const Token& Previous() const;
	bool AtEnd() const;
	const Token& Advance();
	bool MatchAny(const std::vector<TokenType>& types);
	bool Check(TokenType type) const;
	bool IsPlace(const Expression& e);
	bool CheckAhead(std::size_t offset, TokenType type) const;
	bool IsGenericCallAhead() const;
	const Token& Expect(TokenType type, const std::string& msg);
	[[noreturn]]
	void Fail(const Token& at, const std::string& msg);
	void Synchronize();
	void ExpectSemicolon(const std::string& msg);
	void Recover(std::size_t startPos, int startDepth, int startBlock);
	void AddError(int line, int col, const std::string& msg);

	ExpressionPointer Expression();
	ExpressionPointer ParseBinary(std::size_t level);
	ExpressionPointer Unary();
	ExpressionPointer Postfix();
	ExpressionPointer Primary();

	StatementPointer Declaration();
	StatementPointer RefDeclaration();
	StatementPointer Statement();
	StatementPointer SimpleStatement(bool expectSemi = true);

	StatementPointer ParseBlock();
	StatementPointer ParseIf();
	StatementPointer ParseContract();
	StatementPointer ParseInvariant(const std::string& typeName);
	StatementPointer ParseWhile();
	StatementPointer Body();
	StatementPointer ParseReturn();
	StatementPointer ParseBreak();
	StatementPointer ParseContinue();
        StatementPointer ParseTry();
        StatementPointer ParseThrow();
	StatementPointer ParseFunction();
	StatementPointer ParseFor();
	ExpressionPointer Cast();
	ExpressionPointer ParseInterpolated();
	StatementPointer ParseTypeDecl();
        StatementPointer ParseEnumDecl();
        long long ParseEnumValue();
	StatementPointer ParseImport();
	StatementPointer ParseValidation();
	StatementPointer ParseValidate();
	std::string ParseOperatorName();
	std::string ParseType(bool allowVoid);
	std::string ParseFunctionType();
	std::vector<std::string> ParseTypeParams();
	Field ParseField(bool isPrivate);

private:
	const std::vector<Token>& mTokens;
	std::size_t mPos = 0;
	int mDepth = 0;
	int  mBlockDepth = 0;
	std::vector<ParseError> mErrors;
	bool mPanic = false;
	std::string mFile;
	bool mInValidate = false;
};

#endif // !PARSER_H