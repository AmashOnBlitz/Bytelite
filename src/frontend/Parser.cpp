#include "Parser.h"
#include <cctype>
#include <charconv>

namespace {
	struct ParseFailure {};
	const int MAX_DEPTH = 100;
	int sValidations = 0;
	const std::vector<std::vector<TokenType>> LEVELS = {
	{ TokenType::QuestionQuestion },
	{ TokenType::KwOr },
	{ TokenType::KwAnd },
	{ TokenType::EqualEqual,
	TokenType::BangEqual,
	TokenType::EqualEqualEqual,
	TokenType::BangEqualEqual },
	{ TokenType::Less,
	TokenType::LessEqual,
	TokenType::Greater,
	TokenType::GreaterEqual },
	{ TokenType::Plus,
	TokenType::Minus },
	{ TokenType::Star,
	TokenType::Slash,
	TokenType::Percent },
	};
}

Parser::Parser(const std::vector<Token>& Tokens, std::string file) : mTokens(Tokens), mFile(std::move(file))
{
}

ExpressionPointer Parser::ParseExpression()
{
	mErrors.clear();
	mPos = 0;
	mDepth = 0;
	try {
		ExpressionPointer expr = Expression();
		if (!AtEnd()) {
			Fail(Current(), "unexpected token after expression");
		}
		return expr;
	}
	catch (const ParseFailure&) {
		return nullptr;
	}
}

const std::vector<ParseError>& Parser::Errors()
{
	return this->mErrors;
}

const Token& Parser::Current() const
{
	return mTokens[mPos];
}

const Token& Parser::Previous() const
{
	return mTokens[mPos - 1];
}

bool Parser::AtEnd() const
{
	return Current().type == TokenType::EndOfFile;
}

const Token& Parser::Advance()
{
	if (!AtEnd()) mPos++;
	return Previous();
}

bool Parser::MatchAny(const std::vector<TokenType>& types)
{
	for (TokenType t : types) {
		if (Check(t)) {
			Advance();
			return true;
		}
	}
	return false;
}

bool Parser::Check(TokenType type) const
{
	return Current().type == type;
}


const Token& Parser::Expect(TokenType type, const std::string& msg) {
	if (Check(type)) return Advance();
	Fail(Current(), msg);
}

void Parser::Fail(const Token& at, const std::string& msg) {
	AddError(at.line, at.column, msg);
	throw ParseFailure{};
}

ExpressionPointer Parser::Expression()
{
	return ParseBinary(0);
}

ExpressionPointer Parser::ParseBinary(std::size_t level) {
	if (level == LEVELS.size()) return Cast();

	ExpressionPointer left = ParseBinary(level + 1);
	if (level == 0) {
		if (MatchAny({ TokenType::QuestionQuestion })) {
			const Token op = Previous();
			ExpressionPointer right = ParseBinary(level + 1);
			left = std::make_unique<NullCoalesceExpr>(std::move(left), std::move(right), op.line, op.column);
		}
		else if (MatchAny({ TokenType::QuestionMark })) {
			const Token qmark = Previous();
			ExpressionPointer then_expr = ParseBinary(level + 1);
			Expect(TokenType::Colon, "expected ':' after '?' in ternary expression");
			ExpressionPointer else_expr = ParseBinary(0);
			left = std::make_unique<TernaryExpr>(std::move(left), std::move(then_expr), std::move(else_expr), qmark.line, qmark.column);
		}
	}
	else {
		while (MatchAny(LEVELS[level])) {
			const Token& op = Previous();
			ExpressionPointer right = ParseBinary(level + 1);
			left = std::make_unique<BinaryExpr>(
				std::string(op.lexeme), std::move(left), std::move(right), op.line, op.column);
		}
	}
	return left;
}

ExpressionPointer Parser::Unary() {
	if (++mDepth > MAX_DEPTH) Fail(Current(), "expression is nested too deeply");

	ExpressionPointer result;
	if (MatchAny({ TokenType::Minus, TokenType::KwNot })) {
		const Token& op = Previous();
		ExpressionPointer operand = Unary();
		result = std::make_unique<UnaryExpr>(std::string(op.lexeme), std::move(operand), op.line, op.column);
	}
	else {
		//result = Primary();
		result = Postfix();
	}
	mDepth--;
	return result;
}

/* again for ref - removed 30-11-2026
ExpressionPointer Parser::Postfix() {
	ExpressionPointer expr = Primary();

	while (true)
	{
		if (MatchAny({ TokenType::LParen })) {
			std::vector<ExpressionPointer> args;
			if (!Check(TokenType::RParen)) {
				do {
					args.push_back(Expression());
				} while (MatchAny({ TokenType::Comma }));
			}
			Expect(TokenType::RParen, "expected ')' after arguments");
			int line = expr->line, col = expr->column;
			expr = std::make_unique<CallExpr>(std::move(expr), std::move(args), line, col);
		}
		else if (MatchAny({ TokenType::LBracket })) {
			ExpressionPointer index = Expression();
			Expect(TokenType::RBracket, "expected ']' after index");
			int line = expr->line, col = expr->column;
			expr = std::make_unique<IndexExpr>(std::move(expr), std::move(index), line, col);
		}
		else {
			break;
		}
	}
	return expr;
}
*/

ExpressionPointer Parser::Postfix() {
	ExpressionPointer expr = Primary();

	while (true)
	{
		std::vector<std::string> typeArgs;
		if (Check(TokenType::Less) && dynamic_cast<IdentExpr*>(expr.get()) && IsGenericCallAhead()) {
			Advance();
			do {
				typeArgs.push_back(ParseType(false));
			} while (MatchAny({ TokenType::Comma }));
			Expect(TokenType::Greater, "expected '>' after type arguments");
		}

		if (MatchAny({ TokenType::LParen })) {
			std::vector<ExpressionPointer> args;
			if (!Check(TokenType::RParen)) {
				do {
					args.push_back(Expression());
				} while (MatchAny({ TokenType::Comma }));
			}
			Expect(TokenType::RParen, "expected ')' after arguments");
			int line = expr->line, col = expr->column;
			expr = std::make_unique<CallExpr>(
				std::move(expr),
				std::move(args),
				std::move(typeArgs),
				line,
				col
			);
		}
		else if (Check(TokenType::LBracket) && CheckAhead(1, TokenType::RBracket) && dynamic_cast<IdentExpr*>(expr.get())) {
			std::string typeName = static_cast<IdentExpr*>(expr.get())->name;
			while (Check(TokenType::LBracket) && CheckAhead(1, TokenType::RBracket)) {
				Advance();
				Advance();
				typeName += "[]";
			}
			int line = expr->line, col = expr->column;
			expr = std::make_unique<TypeExpr>(typeName, line, col);
		}
		else if (MatchAny({ TokenType::LBracket })) {
			ExpressionPointer index = Expression();
			Expect(TokenType::RBracket, "expected ']' after index");
			int line = expr->line, col = expr->column;
			expr = std::make_unique<IndexExpr>(std::move(expr), std::move(index), line, col);
		}
		else if (MatchAny({ TokenType::Dot })) {
			const Token member = Expect(TokenType::Identifier, "expected a member name after '.'");
			int line = expr->line, col = expr->column;
			expr = std::make_unique<MemberExpr>(std::move(expr), std::string(member.lexeme), line, col);
		}
		else if (MatchAny({ TokenType::QuestionDot })) {
			const Token member = Expect(TokenType::Identifier, "expected a member name after '?.'");
			int line = expr->line, col = expr->column;
			expr = std::make_unique<NullAwareMemberExpr>(std::move(expr), std::string(member.lexeme), line, col);
		}
		else {
			break;
		}
	}
	return expr;
}

ExpressionPointer Parser::Primary() {
	const Token t = Current();

	switch (t.type) {
	case TokenType::IntLiteral: {
		Advance();
		long long value = 0;
		auto res = std::from_chars(t.lexeme.data(), t.lexeme.data() + t.lexeme.size(), value);
		if (res.ec != std::errc()) Fail(t, "integer literal is too large");
		return std::make_unique<IntExpr>(value, t.line, t.column);
	}
	case TokenType::FloatLiteral: {
		Advance();
		double value = 0;
		auto res = std::from_chars(
			t.lexeme.data(),
			t.lexeme.data() + t.lexeme.size(),
			value
		);
		if (res.ec != std::errc()) Fail(t, "float literal is out of range");
		return std::make_unique<FloatExpr>(value, t.line, t.column);
	}
	case TokenType::KwTrue:
		Advance();
		return std::make_unique<BoolExpr>(true, t.line, t.column);
	case TokenType::KwFalse:
		Advance();
		return std::make_unique<BoolExpr>(false, t.line, t.column);
	case TokenType::KwNull:
		Advance();
		return std::make_unique<NullExpr>(t.line, t.column);
	case TokenType::StringLiteral: {
		Advance();
		std::string inner = Unescape(t.lexeme.substr(1, t.lexeme.size() - 2));
		return std::make_unique<StringExpr>(std::move(inner), t.line, t.column);
	}
	case TokenType::StringStart:
		return ParseInterpolated();
	case TokenType::KwInt:
	case TokenType::KwFloat:
	case TokenType::KwBool:
	case TokenType::KwString:
	case TokenType::KwVoid:
	case TokenType::KwStruct:
        case TokenType::KwClass:
        case TokenType::KwEnum: {
		Advance();
		std::string typeName = std::string(t.lexeme);
                const bool canBeArray = t.type != TokenType::KwStruct && t.type != TokenType::KwClass && t.type != TokenType::KwEnum;
		while (canBeArray && Check(TokenType::LBracket) && CheckAhead(1, TokenType::RBracket)) {
			Advance();
			Advance();
			typeName += "[]";
		}
		return std::make_unique<TypeExpr>(typeName, t.line, t.column);
	}
	case TokenType::KwSelf:
		Advance();
		return std::make_unique<IdentExpr>("self", t.line, t.column);
	case TokenType::KwFunction: {
		Advance();
		std::string typeName = ParseFunctionType();
		while (Check(TokenType::LBracket) && CheckAhead(1, TokenType::RBracket)) {
			Advance();
			Advance();
			typeName += "[]";
		}
		return std::make_unique<TypeExpr>(typeName, t.line, t.column);
	}
	case TokenType::Identifier: {
		std::string name = std::string(Advance().lexeme);
		if (Check(TokenType::LBrace)) {
			Advance();
			std::vector<NamedFieldInit> fields;
			if (!Check(TokenType::RBrace)) {
				do {
					const Token fieldName = Expect(TokenType::Identifier, "expected field name");
					Expect(TokenType::Colon, "expected ':' after field name");
					ExpressionPointer value = Expression();
					fields.push_back({ std::string(fieldName.lexeme), std::move(value), fieldName.line, fieldName.column });
				} while (MatchAny({ TokenType::Comma }));
			}
			Expect(TokenType::RBrace, "expected '}' after Struct fields");
			return std::make_unique<StructLiteralExpr>(name, std::move(fields), t.line, t.column);
		}
		return std::make_unique<IdentExpr>(name, t.line, t.column);
	}
	case TokenType::LParen: {
		Advance();
		if (++mDepth > MAX_DEPTH) Fail(t, "expression is nested too deeply");
		ExpressionPointer inner = Expression();
		mDepth--;
		Expect(TokenType::RParen, "expected ')' after expression");
		return inner;
	}
	case TokenType::LBracket: {
		Advance();
		std::vector<ExpressionPointer> elements;

		if (!Check(TokenType::RBracket)) {
			do {
				elements.push_back(Expression());
			} while (MatchAny({ TokenType::Comma }));
		}

		Expect(TokenType::RBracket, "expected ']' after array elements");

		return std::make_unique<ArrayExpr>(
			std::move(elements),
			t.line,
			t.column
		);
	}
	default:
		Fail(t, "expected an expression");
	}
}

StatementPointer Parser::RefDeclaration()
{
	const Token keyword = Advance();
	const Token name = Expect(
		TokenType::Identifier,
		"expected a variable name"
	);
	std::string typeName;

	if (MatchAny({ TokenType::Colon })) {
		typeName = ParseType(false);
	}
	if (!MatchAny({ TokenType::Equal })) {
		Fail(name, "a reference needs a variable to point at, like ref " + std::string(name.lexeme) + " = other;");
	}
	ExpressionPointer target = Expression();
	ExpectSemicolon("expected ';' after reference declaration");

	auto decl = std::make_unique<VarDeclStatement>(
		true,
		std::string(name.lexeme),
		std::move(typeName),
		std::move(target),
		keyword.line,
		keyword.column
	);
	decl->isRef = true;
	return decl;
}

StatementPointer Parser::Declaration()
{
	const Token keyword = Advance();
	bool isMutable = (keyword.type == TokenType::KwVar);
	const Token name = Expect(
		TokenType::Identifier,
		"expected a variable name"
	);
	std::string typeName;

	if (MatchAny({ TokenType::Colon })) {
		typeName = ParseType(false);
	}
	ExpressionPointer equatedVal;
	if (MatchAny({ TokenType::Equal })) {
		equatedVal = Expression();
	}
	else if (!isMutable) {
		Fail(name, "immutable variable '" + std::string(name.lexeme) + "' must be initialized");
	}
	else if (typeName.empty()) {
		Fail(name, "cannot infer type of '" + std::string(name.lexeme) + "': add a type or an initializer");
	}
	ExpectSemicolon("expected ';' after declaration");

	return std::make_unique<VarDeclStatement>(
		isMutable,
		std::string(name.lexeme),
		std::move(typeName),
		std::move(equatedVal),
		keyword.line,
		keyword.column
	);
}

StatementPointer Parser::Statement()
{
	if (++mDepth > MAX_DEPTH) Fail(Current(), "statements are nested too deeply");

	StatementPointer result;
	if (Check(TokenType::KwLet) || Check(TokenType::KwVar))
		result = Declaration();

	else if (Check(TokenType::KwRef))
		result = RefDeclaration();

	else if (Check(TokenType::KwIf))
		result = ParseIf();

	else if (Check(TokenType::KwRequires) || Check(TokenType::KwEnsure))
		result = ParseContract();

	else if (Check(TokenType::KwInvariant))
		Fail(Current(), "'invariant' can only be declared inside a Struct or a Class");

	else if (Check(TokenType::KwWhile))
		result = ParseWhile();

	else if (Check(TokenType::LBrace))
		result = ParseBlock();

	else if (Check(TokenType::KwFn) || Check(TokenType::KwNative))
		Fail(Current(), "functions can only be declared at the top level");

	else if (Check(TokenType::KwReturn))
		result = ParseReturn();

	else if (Check(TokenType::KwBreak))
		result = ParseBreak();

	else if (Check(TokenType::KwContinue))
		result = ParseContinue();

        else if (Check(TokenType::KwTry))
                result = ParseTry();

        else if (Check(TokenType::KwThrow))
                result = ParseThrow();

	else if (Check(TokenType::KwFor))
		result = ParseFor();

	else if (Check(TokenType::KwStruct) || Check(TokenType::KwClass))
		Fail(Current(), "structs and classes can only be declared at the top level");

        else if (Check(TokenType::KwEnum))
                Fail(Current(), "enums can only be declared at the top level");

	else if (Check(TokenType::KwImport))
		Fail(Current(), "imports can only appear at the top level");

	else if (Check(TokenType::KwValidate)) {
		if (!mInValidate)
			Fail(Current(), "'validate' can only appear at the top level or inside a 'validate' block");
		result = ParseValidate();
	}

	else
		result = SimpleStatement();

	mDepth--;
	return result;
}

StatementPointer Parser::SimpleStatement(bool expectSemi)
{
	ExpressionPointer target = Expression();

	if (MatchAny({
		TokenType::Equal,
		TokenType::PlusEqual,
		TokenType::MinusEqual,
		TokenType::StarEqual,
		TokenType::SlashEqual,
		TokenType::ColonEqual })
		) {
		const Token opr = Previous();
		if (!IsPlace(*target)) {
			Fail(opr, "invalid assignment target");
		}

		ExpressionPointer val = Expression();
		if (expectSemi) ExpectSemicolon("expected ';' after expression");
		return std::make_unique<AssignStatement>(
			std::string(opr.lexeme),
			std::move(target),
			std::move(val),
			opr.line,
			opr.column
		);
	}
	if (MatchAny({
		TokenType::PlusPlus,
		TokenType::MinusMinus })
		) {
		const Token opr = Previous();
		if (!IsPlace(*target)) {
			Fail(opr, "invalid increment/decrement target");
		}

		if (expectSemi) ExpectSemicolon("expected ';' after expression");
		return std::make_unique<AssignStatement>(
			std::string(opr.lexeme),
			std::move(target),
			nullptr,
			opr.line,
			opr.column
		);
	}
	const int line = target->line;
	const int column = target->column;
	if (expectSemi)
		ExpectSemicolon("expected ';' after expression");

	return std::make_unique<ExprStatement>(
		std::move(target),
		line,
		column
	);
}

StatementPointer Parser::ParseBlock()
{
	const Token openBrace = Advance();
	mBlockDepth++;
	std::vector<StatementPointer> statements;

	while (!Check(TokenType::RBrace) && !AtEnd()) {
		const std::size_t startPos = mPos;
		const int startDepth = mDepth;
		const int startBlock = mBlockDepth;
		try {
			statements.push_back(Statement());
		}
		catch (const ParseFailure&) {
			Recover(startPos, startDepth, startBlock);
		}
	}
	Expect(TokenType::RBrace, "expected '}' to close block");
	mBlockDepth--;
	return std::make_unique<BlockStatement>(
		std::move(statements), openBrace.line, openBrace.column);
}

StatementPointer Parser::ParseIf()
{
	const Token currentChar = Advance();
	Expect(TokenType::LParen, "expected '(' after 'if'");
	ExpressionPointer cond = Expression();
	Expect(TokenType::RParen, "expected ')' after condition");

	StatementPointer thenBranch = Body();
	StatementPointer elseBranch;
	if (MatchAny({ TokenType::KwElse })) {
		elseBranch = Body();
	}
	return std::make_unique<IfStatement>(
		std::move(cond),
		std::move(thenBranch),
		std::move(elseBranch),
		currentChar.line,
		currentChar.column
	);
}

StatementPointer Parser::ParseContract()
{
	const Token kw = Advance();
	ExpressionPointer cond = Expression();
	if (!Check(TokenType::Identifier) || Current().lexeme != "fallback")
		Fail(Current(), "expected 'fallback' after the '" + std::string(kw.lexeme) + "' condition");
	Advance();

	StatementPointer fallback = Body();
	auto check = std::make_unique<IfStatement>(
		std::move(cond),
		std::make_unique<BlockStatement>(std::vector<StatementPointer>{}, kw.line, kw.column),
		std::move(fallback),
		kw.line,
		kw.column
	);
	check->contract = std::string(kw.lexeme);
	return check;
}

StatementPointer Parser::ParseInvariant(const std::string& typeName)
{
	const Token kw = Advance();
	Expect(TokenType::LBrace, "expected '{' after 'invariant'");
	mBlockDepth++;

	std::vector<StatementPointer> rules;
	while (!Check(TokenType::RBrace) && !AtEnd()) {
		const std::size_t startPos = mPos;
		const int startDepth = mDepth;
		const int startBlock = mBlockDepth;
		try {
			const Token first = Current();
			ExpressionPointer rule = Expression();
			const Token last = Previous();
			ExpectSemicolon("expected ';' after invariant rule");

			const std::string text(first.lexeme.data(), last.lexeme.data() + last.lexeme.size());
			auto failure = std::make_unique<ThrowStatement>(
				std::make_unique<StringExpr>(
					"invariant of '" + typeName + "' broken: " + text, first.line, first.column),
				first.line,
				first.column
			);
			auto check = std::make_unique<IfStatement>(
				std::move(rule),
				std::make_unique<BlockStatement>(std::vector<StatementPointer>{}, first.line, first.column),
				std::move(failure),
				first.line,
				first.column
			);
			check->contract = std::string(kw.lexeme);
			check->placed = true;
			rules.push_back(std::move(check));
		}
		catch (const ParseFailure&) {
			Recover(startPos, startDepth, startBlock);
		}
	}
	Expect(TokenType::RBrace, "expected '}' to close invariant");
	mBlockDepth--;

	return std::make_unique<FunctionStatement>(
		std::string(kw.lexeme),
		std::vector<Parameter>{},
		"Void",
		std::make_unique<BlockStatement>(std::move(rules), kw.line, kw.column),
		false,
		kw.line,
		kw.column
	);
}

StatementPointer Parser::ParseWhile()
{
	const Token currChar = Advance();
	Expect(TokenType::LParen, "expected '(' after 'while'");
	ExpressionPointer cond = Expression();
	Expect(TokenType::RParen, "expected ')' after condition");

	StatementPointer body = Body();
	return std::make_unique<WhileStatement>(
		std::move(cond),
		std::move(body),
		currChar.line,
		currChar.column
	);
}

StatementPointer Parser::Body()
{
	if (Check(TokenType::KwLet) || Check(TokenType::KwVar) || Check(TokenType::KwRef))
		Fail(Current(), "declaration is not allowed here, use braces");
	return Statement();
}

StatementPointer Parser::ParseReturn()
{
	const Token kw = Advance();
	ExpressionPointer value;

	if (!Check(TokenType::Semicolon))
		value = Expression();

	ExpectSemicolon("expected ';' after return");
	return std::make_unique<ReturnStatement>(
		std::move(value),
		kw.line,
		kw.column
	);
}

StatementPointer Parser::ParseBreak()
{
	const Token kw = Advance();
	ExpectSemicolon("expected ';' after break");

	return std::make_unique<BreakStatement>(
		kw.line,
		kw.column
	);
}

StatementPointer Parser::ParseContinue()
{
	const Token kw = Advance();
	ExpectSemicolon("expected ';' after continue");
	return std::make_unique<ContinueStatement>(
		kw.line,
		kw.column
	);
}

StatementPointer Parser::ParseTry()
{
        const Token kw = Advance();
        if (!Check(TokenType::LBrace))
                Fail(Current(), "expected '{' after 'try'");
        StatementPointer tryBody = ParseBlock();

        std::vector<CatchClause> catches;
        while (Check(TokenType::KwCatch)) {
                const Token catchKw = Advance();
                Expect(TokenType::LParen, "expected '(' after 'catch'");

                const Token name = Expect(TokenType::Identifier, "expected an exception variable name after 'catch ('");
                std::string typeName;
                if (MatchAny({ TokenType::Colon }))
                        typeName = ParseType(false);
                Expect(TokenType::RParen, "expected ')' after catch variable");

                if (!Check(TokenType::LBrace))
                        Fail(Current(), "expected '{' after catch clause");
                StatementPointer body = ParseBlock();

                CatchClause clause;
                clause.name = std::string(name.lexeme);
                clause.typeName = typeName;
                clause.body = std::move(body);
                clause.line = catchKw.line;
                clause.column = catchKw.column;
                catches.push_back(std::move(clause));
        }

        if (catches.empty())
				Fail(kw, "'try' needs at least one 'catch' clause");

        StatementPointer finallyBody;
        if (MatchAny({ TokenType::KwFinally })) {
                if (!Check(TokenType::LBrace))
                        Fail(Current(), "expected '{' after 'finally'");
                finallyBody = ParseBlock();
        }

        return std::make_unique<TryStatement>(
                std::move(tryBody),
                std::move(catches),
                std::move(finallyBody),
                kw.line,
                kw.column
        );
}

StatementPointer Parser::ParseThrow()
{
        const Token kw = Advance();
        ExpressionPointer value = Expression();
        ExpectSemicolon("expected ';' after throw");
        return std::make_unique<ThrowStatement>(
                std::move(value),
                kw.line,
                kw.column
        );
}

StatementPointer Parser::ParseValidation()
{
	const Token kw = Current();
	mInValidate = true;
	StatementPointer body = ParseValidate();
	mInValidate = false;

	auto function = std::make_unique<FunctionStatement>(
		"validate$" + std::to_string(++sValidations),
		std::vector<Parameter>{},
		"Void",
		std::move(body),
		false,
		kw.line,
		kw.column
	);
	function->isValidation = true;
	function->location = mFile + ":" + std::to_string(kw.line);
	return function;
}

StatementPointer Parser::ParseValidate()
{
	const Token kw = Advance();
	if (Check(TokenType::LBrace))
		return ParseBlock();

	ExpressionPointer cond = Expression();
	if (Check(TokenType::Identifier) && Current().lexeme == "expect") {
		const Token expect = Advance();
		ExpressionPointer expected = Expression();
		cond = std::make_unique<BinaryExpr>("==", std::move(cond), std::move(expected), expect.line, expect.column);
	}
	ExpectSemicolon("expected ';' after validate");

	auto failure = std::make_unique<ThrowStatement>(
		std::make_unique<StringExpr>("validate failed at " + mFile + ":" + std::to_string(kw.line), kw.line, kw.column),
		kw.line,
		kw.column
	);
	auto check = std::make_unique<UnaryExpr>("not", std::move(cond), kw.line, kw.column);
	check->isValidation = true;
	return std::make_unique<IfStatement>(
		std::move(check),
		std::move(failure),
		nullptr,
		kw.line,
		kw.column
	);
}

StatementPointer Parser::ParseFunction()
{
	bool isNative = false;
	if (Check(TokenType::KwNative)) {
		Advance();
		isNative = true;
		if (!Check(TokenType::KwFn)) Fail(Current(), "expected 'fn' after 'native'");
	}

	const Token kw = Advance();
	Token name;
	std::string fnName;
	bool isOperator = false;
	if (Check(TokenType::KwOperator)) {
		isOperator = true;
		name = Advance();
		fnName = ParseOperatorName();
	}
	else {
		name = Expect(TokenType::Identifier, "expected a function name");
		fnName = std::string(name.lexeme);
	}

	std::vector<std::string> typeParams;
	if (Check(TokenType::Less)) {
		if (isOperator) Fail(Current(), "operators cannot be generic");
		typeParams = ParseTypeParams();
	}
	Expect(TokenType::LParen, "expected '(' after function name");

	std::vector<Parameter> params;
	if (!Check(TokenType::RParen)) {
		do {
			bool isRef = MatchAny({ TokenType::KwRef });
			const Token pname = Expect(TokenType::Identifier, "expected a parameter name");
			Expect(TokenType::Colon, "expected ':' after parameter name");
			std::string ptype = ParseType(false);
			params.push_back({ std::string(pname.lexeme), std::move(ptype), -1, isRef });
		} while (MatchAny({ TokenType::Comma }));
	}

	Expect(TokenType::RParen, "expected ')' after parameters");

	std::string returnType;
	if (fnName == "init") {
		returnType = "Void";
	}
	else {
		Expect(
			TokenType::Arrow,
			"function '" + fnName
			+ "' needs a return type: add '-> type'");
		returnType = ParseType(true);
	}

	StatementPointer body;
	if (isNative) {
		ExpectSemicolon("expected ';' after native function");
	}
	else {
		if (!Check(TokenType::LBrace)) Fail(Current(), "expected '{' before function body");
		body = ParseBlock();
	}

	auto function = std::make_unique<FunctionStatement>(
		fnName,
		std::move(params),
		std::move(returnType),
		std::move(body),
		isNative,
		kw.line,
		kw.column
	);
	function->typeParams = std::move(typeParams);
	return function;
}

std::vector<std::string> Parser::ParseTypeParams()
{
	std::vector<std::string> names;
	Expect(TokenType::Less, "expected '<' before the type parameters");
	do {
		const Token param = Expect(TokenType::Identifier, "expected a type parameter name, like T");
		for (const std::string& seen : names) {
			if (seen == param.lexeme)
				Fail(param, "type parameter '" + seen + "' is declared twice");
		}
		names.push_back(std::string(param.lexeme));
	} while (MatchAny({ TokenType::Comma }));
	Expect(TokenType::Greater, "expected '>' after the type parameters");
	return names;
}

StatementPointer Parser::ParseFor()
{
	const Token kw = Advance();

	Expect(TokenType::LParen, "expected '(' after 'for'");

	if (Check(TokenType::KwVar) && CheckAhead(2, TokenType::KwIn)) {
		Advance();
		const Token name = Expect(TokenType::Identifier, "expected a loop variable name");

		Expect(TokenType::KwIn, "expected 'in' after loop variable");
		ExpressionPointer start = Expression();
		ExpressionPointer end;
		if (!Check(TokenType::RParen)) {
			Expect(TokenType::DotDot, "expected '..' in range loop");
			end = Expression();
		}
		Expect(TokenType::RParen, "expected ')' after range");

		StatementPointer body = Body();
		return std::make_unique<ForRange>(
			std::string(name.lexeme),
			std::move(start),
			std::move(end),
			std::move(body),
			kw.line,
			kw.column
		);
	}

	StatementPointer init;
	if (Check(TokenType::KwVar) || Check(TokenType::KwLet))
		init = Declaration();
	else
		init = SimpleStatement();

	ExpressionPointer condition = Expression();
	ExpectSemicolon("expected ';' after loop condition");
	StatementPointer step = SimpleStatement(false);
	Expect(TokenType::RParen, "expected ')' after for clauses");

	StatementPointer body = Body();

	return std::make_unique<ForStatement>(
		std::move(init),
		std::move(condition),
		std::move(step),
		std::move(body),
		kw.line,
		kw.column
	);
}

ExpressionPointer Parser::Cast()
{
	ExpressionPointer expr = Unary();
	while (MatchAny({ TokenType::KwAs })) {
		const Token op = Previous();
		std::string typeName = ParseType(false);
		expr = std::make_unique<CastExpr>(std::move(expr), std::move(typeName), op.line, op.column);
	}
	return expr;
}

ExpressionPointer Parser::ParseInterpolated()
{
	const Token start = Advance();
	std::vector<std::string> parts;
	std::vector<ExpressionPointer> exprs;
	parts.push_back(Unescape(start.lexeme.substr(1, start.lexeme.size() - 3)));

	while (true) {
		exprs.push_back(Expression());
		if (Check(TokenType::StringMiddle)) {
			const Token mid = Advance();
			parts.push_back(Unescape(mid.lexeme.substr(1, mid.lexeme.size() - 3)));
		}
		else if (Check(TokenType::StringEnd)) {
			const Token end = Advance();
			parts.push_back(Unescape(end.lexeme.substr(1, end.lexeme.size() - 2)));
			break;
		}
		else {
			Fail(Current(), "expected '}' to close interpolation");
		}
	}
	return std::make_unique<InterpolatedExpr>(std::move(parts), std::move(exprs), start.line, start.column);
}

std::string Parser::ParseOperatorName()
{
	if (MatchAny({ TokenType::Plus, TokenType::Minus, TokenType::Star, TokenType::Slash,
				   TokenType::Percent, TokenType::EqualEqual, TokenType::EqualEqualEqual,
				   TokenType::ColonEqual, TokenType::Less,
				   TokenType::LessEqual, TokenType::Greater, TokenType::GreaterEqual })) {
		return "operator" + std::string(Previous().lexeme);
	}
	if (MatchAny({ TokenType::LBracket })) {
		Expect(TokenType::RBracket, "expected ']' in 'operator[]'");
		return "operator[]";
	}
	Fail(Current(), "this operator cannot be overloaded");
}

std::string Parser::ParseFunctionType()
{
	if (Check(TokenType::KwFunction))
		Advance();
	Expect(TokenType::LParen, "expected '(' after 'Function'");
	std::string text = "Function(";
	if (!Check(TokenType::RParen)) {
		do {
			Expect(TokenType::Identifier, "expected a parameter name in the Function type");
			Expect(TokenType::Colon, "expected ':' after the parameter name in the Function type");
			std::string ptype = ParseType(false);
			if (text != "Function(") text += ", ";
			text += ptype;
		} while (MatchAny({ TokenType::Comma }));
	}
	Expect(TokenType::RParen, "expected ')' after the Function parameters");

	std::string returnType = "Void";
	if (MatchAny({ TokenType::Arrow })) {
		returnType = ParseType(true);
	}
	return text + ") -> " + returnType;
}

std::string Parser::ParseType(bool allowVoid)
{
	if (Check(TokenType::KwFunction))
		return ParseFunctionType();

	std::string base;
	if (MatchAny({
		TokenType::KwInt,
		TokenType::KwFloat,
		TokenType::KwBool,
		TokenType::KwString,
		TokenType::KwNull })
		)
	{
		base = std::string(Previous().lexeme);
	}
	else if (Check(TokenType::Identifier)) {
		base = std::string(Advance().lexeme);
	}
	else if (allowVoid && MatchAny({ TokenType::KwVoid })) {
		return "Void";
	}
	else {
		Fail(Current(), "expected a type name");
	}

	while (true) {
		if (MatchAny({ TokenType::LBracket })) {
			Expect(TokenType::RBracket, "expected ']' in array type");
			base += "[]";
		}
		else if (MatchAny({ TokenType::QuestionMark })) {
			base += "?";
		}
		else {
			break;
		}
	}
	return base;
}


std::vector<StatementPointer> Parser::ParseProgram() {
	mErrors.clear();
	mPos = 0;
	mDepth = 0;
	mBlockDepth = 0;
	std::vector<StatementPointer> program;
	while (!AtEnd()) {
		const std::size_t startPos = mPos;
		const int startDepth = mDepth;
		const int startBlock = mBlockDepth;
		mInValidate = false;
		try {
                        if (Check(TokenType::KwFn))
                                program.push_back(ParseFunction());
                        else if (Check(TokenType::KwNative)) {
                                if (CheckAhead(1, TokenType::KwFn))
				program.push_back(ParseFunction());
                                else if (CheckAhead(1, TokenType::KwEnum))
                                        program.push_back(ParseEnumDecl());
                                else if (CheckAhead(1, TokenType::KwStruct))
                                        program.push_back(ParseTypeDecl());
                                else if (CheckAhead(1, TokenType::KwClass))
                                        Fail(Current(), "a native Class is not supported yet; use a native Struct");
                                else
                                        Fail(Current(), "expected 'fn', 'Enum' or 'Struct' after 'native'");
                        }
                        else if (Check(TokenType::KwEnum))
                                program.push_back(ParseEnumDecl());
			else if (Check(TokenType::KwStruct) || Check(TokenType::KwClass))
				program.push_back(ParseTypeDecl());
			else if (Check(TokenType::KwImport))
				program.push_back(ParseImport());
			else if (Check(TokenType::KwValidate))
				program.push_back(ParseValidation());
			else if (Check(TokenType::KwLet) || Check(TokenType::KwVar))
				program.push_back(Declaration());
			else if (Check(TokenType::KwRef))
				program.push_back(RefDeclaration());
			else if (Check(TokenType::Semicolon))
				Advance();
			else
				Fail(Current(), "statements must be inside a function");
		}
		catch (const ParseFailure&) {
			Recover(startPos, startDepth, startBlock);
		}
	}
	return program;
}

bool Parser::IsPlace(const ::Expression& e) {
	return dynamic_cast<const IdentExpr*>(&e) != nullptr ||
		dynamic_cast<const IndexExpr*>(&e) != nullptr ||
		dynamic_cast<const MemberExpr*>(&e) != nullptr;
}

void Parser::Synchronize()
{
	int braceDepth = 0;

	while (!AtEnd())
	{
		if (braceDepth == 0 &&
			mPos > 0 &&
			Previous().type == TokenType::Semicolon)
			return;

		if (braceDepth == 0 &&
			(Check(TokenType::KwLet) ||
			 Check(TokenType::KwVar) ||
			 Check(TokenType::KwIf) ||
			 Check(TokenType::KwWhile) ||
			 Check(TokenType::KwFor) ||
			 Check(TokenType::KwFn) ||
			 Check(TokenType::KwReturn) ||
			 Check(TokenType::KwBreak) ||
			 Check(TokenType::KwNative) ||
			 Check(TokenType::KwStruct) ||
			 Check(TokenType::KwClass) ||
                         Check(TokenType::KwEnum) ||
			 Check(TokenType::KwImport) ||
			 Check(TokenType::KwValidate) ||
			 Check(TokenType::KwPrivate) ||
			 Check(TokenType::KwRequires) ||
			 Check(TokenType::KwEnsure) ||
			 Check(TokenType::KwInvariant) ||
                         Check(TokenType::KwTry) ||
                         Check(TokenType::KwCatch) ||
                         Check(TokenType::KwFinally) ||
                         Check(TokenType::KwThrow) ||
			 Check(TokenType::KwContinue)))
		{
			return;
		}

		if (Check(TokenType::LBrace))
		{
			braceDepth++;
			Advance();
			continue;
		}

		if (Check(TokenType::RBrace))
		{
			if (braceDepth > 0)
			{
				braceDepth--;
				Advance();
				continue;
			}
			if (mBlockDepth > 0)
				return;
			Advance();
			return;
		}

		Advance();
	}
}

void Parser::ExpectSemicolon(const std::string& msg)
{
	if (Check(TokenType::Semicolon)) { Advance(); return; }
	const Token& last = Previous();
	AddError(last.line, last.column + static_cast<int>(last.lexeme.size()), msg);
	throw ParseFailure{};
}

void Parser::Recover(std::size_t startPos, int startDepth, int startBlock)
{
	mDepth = startDepth;
	mBlockDepth = startBlock;
	if (mPos == startPos && !AtEnd()) Advance();
	Synchronize();
	mPanic = false;
}

void Parser::AddError(int line, int col, const std::string& msg)
{
	if (mPanic) return;
	mErrors.push_back({ line, col, msg });
	mPanic = true;
}

bool Parser::CheckAhead(std::size_t offset, TokenType type) const
{
	if (mPos + offset >= mTokens.size()) return false;
	return mTokens[mPos + offset].type == type;
}

bool Parser::IsGenericCallAhead() const
{
	std::size_t i = 1;
	std::size_t count = 0;
	std::vector<std::size_t> names;

	while (true) {
		if (!(
			CheckAhead(i, TokenType::KwInt) ||
			CheckAhead(i, TokenType::KwFloat) ||
			CheckAhead(i, TokenType::KwBool) ||
			CheckAhead(i, TokenType::KwString) ||
			CheckAhead(i, TokenType::KwNull) ||
			CheckAhead(i, TokenType::Identifier)))
			return false;
		if (CheckAhead(i, TokenType::Identifier))
			names.push_back(i);
		count++;
		i++;
		while (true) {
			if (CheckAhead(i, TokenType::LBracket) && CheckAhead(i + 1, TokenType::RBracket))
				i += 2;
			else if (CheckAhead(i, TokenType::QuestionMark))
				i++;
			else
				break;
		}
		if (CheckAhead(i, TokenType::Comma)) {
			i++;
			continue;
		}
		break;
	}

	if (!(CheckAhead(i, TokenType::Greater) && CheckAhead(i + 1, TokenType::LParen)))
		return false;

	if (count > 1) {
		for (std::size_t at : names) {
			const std::string_view lexeme = mTokens[mPos + at].lexeme;
			if (lexeme.empty() || !std::isupper(static_cast<unsigned char>(lexeme[0])))
				return false;
		}
	}
	return true;
}

StatementPointer Parser::ParseTypeDecl()
{
        bool isNative = false;
        if (Check(TokenType::KwNative)) {
                Advance();
                isNative = true;
        }
	const Token kw = Advance();
	const bool isClass = (kw.type == TokenType::KwClass);
        if (isNative && isClass)
                Fail(kw, "a native Class is not supported yet; use a native Struct");
	const Token name = Expect(TokenType::Identifier, "expected a type name");
	Expect(TokenType::LBrace, "expected '{' after type name");
	mBlockDepth++;

	std::vector<Field> fields;
	std::vector<StatementPointer> methods;
	bool hasInvariant = false;

	while (!Check(TokenType::RBrace) && !AtEnd()) {
		const std::size_t startPos = mPos;
		const int startDepth = mDepth;
		const int startBlock = mBlockDepth;
		try {
			const bool isPrivate = MatchAny({ TokenType::KwPrivate });
			if (Check(TokenType::KwFn)) {
				if (!isClass) Fail(Current(), "Structs cannot have methods; use a Class");
				const Token methodStart = Current();
				StatementPointer m = ParseFunction();
				if (!static_cast<FunctionStatement*>(m.get())->typeParams.empty())
					Fail(methodStart, "methods cannot have type parameters yet; use a generic function instead");
				static_cast<FunctionStatement*>(m.get())->isPrivate = isPrivate;
				methods.push_back(std::move(m));
			}
			else if (Check(TokenType::KwLet) || Check(TokenType::KwVar)) {
				fields.push_back(ParseField(isPrivate));
			}
			else if (Check(TokenType::KwInvariant)) {
				if (isPrivate) Fail(Current(), "an invariant cannot be private");
				if (hasInvariant) Fail(Current(), "'" + std::string(name.lexeme) + "' already has an invariant; put every rule in one");
				hasInvariant = true;
				methods.push_back(ParseInvariant(std::string(name.lexeme)));
			}
			else {
				Fail(Current(), "expected a field or a method");
			}
		}
		catch (const ParseFailure&) {
			Recover(startPos, startDepth, startBlock);
		}
	}
	Expect(TokenType::RBrace, "expected '}' to close type body");
	mBlockDepth--;
        auto decl = std::make_unique<TypeDeclStatement>(
		isClass,
		std::string(name.lexeme),
		std::move(fields),
		std::move(methods),
		kw.line,
		kw.column
	);
        decl->isNative = isNative;
        return decl;
}

StatementPointer Parser::ParseEnumDecl()
{
        bool isNative = false;
        if (Check(TokenType::KwNative)) {
                Advance();
                isNative = true;
        }
        const Token kw = Advance();
        const Token name = Expect(TokenType::Identifier, "expected an enum name");
        Expect(TokenType::LBrace, "expected '{' after enum name");
        mBlockDepth++;

        std::vector<EnumMember> members;
        while (!Check(TokenType::RBrace) && !AtEnd()) {
                const std::size_t startPos = mPos;
                const int startDepth = mDepth;
                const int startBlock = mBlockDepth;
                try {
                        const Token member = Expect(TokenType::Identifier, "expected an enum value name");
                        bool hasValue = false;
                        long long value = 0;
                        if (MatchAny({ TokenType::Equal })) {
                                hasValue = true;
                                value = ParseEnumValue();
                        }
                        ExpectSemicolon("expected ';' after enum value");
                        members.push_back({ std::string(member.lexeme), hasValue, value, member.line, member.column });
                }
                catch (const ParseFailure&) {
                        Recover(startPos, startDepth, startBlock);
                }
        }
        Expect(TokenType::RBrace, "expected '}' to close enum body");
        mBlockDepth--;
        return std::make_unique<EnumDeclStatement>(
                isNative,
                std::string(name.lexeme),
                std::move(members),
                kw.line,
                kw.column
        );
}

long long Parser::ParseEnumValue()
{
        const Token at = Current();
        ExpressionPointer expr = Expression();
        bool negative = false;
        const ::Expression* inner = expr.get();
        if (auto* unary = dynamic_cast<const UnaryExpr*>(inner)) {
                if (unary->op != "-") Fail(at, "an enum value must be an Int literal");
                negative = true;
                inner = unary->operand.get();
        }
        const auto* number = dynamic_cast<const IntExpr*>(inner);
        if (!number) Fail(at, "an enum value must be an Int literal");
        return negative ? -number->value : number->value;
}

StatementPointer Parser::ParseImport()
{
	const Token kw = Advance();

	if (Check(TokenType::Identifier) && Current().lexeme == "cpp") {
		Advance();
		std::string header;
		bool isSystem = false;

		if (Check(TokenType::StringLiteral)) {
			const Token text = Advance();
			header = Unescape(text.lexeme.substr(1, text.lexeme.size() - 2));
		}
		else if (MatchAny({ TokenType::Less })) {
			isSystem = true;
			while (!Check(TokenType::Greater)) {
				if (AtEnd() || Check(TokenType::Semicolon))
					Fail(Current(), "expected '>' to close the C++ header name");
				header += std::string(Advance().lexeme);
			}
			Advance();
		}
		else {
			Fail(Current(), "import cpp needs a header, like import cpp \"util.h\"; or import cpp <vector>;");
		}

		if (header.empty())
			Fail(Current(), "import cpp needs a header name");
		ExpectSemicolon("expected ';' after import cpp");

		auto imp = std::make_unique<ImportStatement>(header, kw.line, kw.column);
		imp->isCpp = true;
		imp->isSystemHeader = isSystem;
		return imp;
	}

	if (!Check(TokenType::StringLiteral))
		Fail(Current(), "import needs a plain string path, like import \"math\";");
	const Token path = Advance();
	ExpectSemicolon("expected ';' after import");
	return std::make_unique<ImportStatement>(
		Unescape(path.lexeme.substr(1, path.lexeme.size() - 2)), kw.line, kw.column);
}

Field Parser::ParseField(bool isPrivate)
{
	const Token kw = Advance();
	const Token name = Expect(TokenType::Identifier, "expected a field name");
	Expect(TokenType::Colon, "expected ':' after field name (fields need a type)");
	std::string typeName = ParseType(false);
	ExpressionPointer init;
	if (MatchAny({ TokenType::Equal })) init = Expression();
	ExpectSemicolon("expected ';' after field");
	return Field{
		kw.type == TokenType::KwVar,
		isPrivate,
		std::string(name.lexeme),
		std::move(typeName),
		std::move(init),
		kw.line,
		kw.column
	};
}
