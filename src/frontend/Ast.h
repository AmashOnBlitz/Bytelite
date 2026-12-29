#ifndef AST_H
#define AST_H
#include <cctype>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

class Type;
class Expression;
class Statement;
struct FunctionSymbol;
struct NativeConstant;
using ExpressionPointer = std::unique_ptr<Expression>;
using StatementPointer = std::unique_ptr<Statement>;
using TypeBindings = std::map<std::string, std::string>;
#define OVERRIDE__TO_STRING__FUNCTION std::string ToString() const override
#define OVERRIDE__CLONE__EXPR ExpressionPointer Clone([[maybe_unused]] const TypeBindings& bindings) const override
#define OVERRIDE__CLONE__STMT StatementPointer Clone([[maybe_unused]] const TypeBindings& bindings) const override

inline std::string SubstituteType(const std::string& type, const TypeBindings& bindings)
{
	if (bindings.empty()) return type;
	std::string out;
	std::size_t i = 0;
	while (i < type.size()) {
		const unsigned char ch = static_cast<unsigned char>(type[i]);
		if (std::isalpha(ch) || ch == '_') {
			const std::size_t start = i;
			while (i < type.size() && (std::isalnum(static_cast<unsigned char>(type[i])) || type[i] == '_'))
				i++;
			const std::string word = type.substr(start, i - start);
			auto found = bindings.find(word);
			out += (found != bindings.end()) ? found->second : word;
		}
		else {
			out += type[i];
			i++;
		}
	}
	return out;
}

inline int HexValue(char c) {
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

inline void AppendUtf8(std::string& out, unsigned long code)
{
	if (code < 0x80) {
		out += static_cast<char>(code);
	}
	else if (code < 0x800) {
		out += static_cast<char>(0xC0 | (code >> 6));
		out += static_cast<char>(0x80 | (code & 0x3F));
	}
	else if (code < 0x10000) {
		out += static_cast<char>(0xE0 | (code >> 12));
		out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
		out += static_cast<char>(0x80 | (code & 0x3F));
	}
	else {
		out += static_cast<char>(0xF0 | (code >> 18));
		out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
		out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
		out += static_cast<char>(0x80 | (code & 0x3F));
	}
}

inline std::string Unescape(std::string_view raw)
{
	std::string out;
	for (std::size_t i = 0; i < raw.size(); i++) {
		if (raw[i] == '\\' && i + 1 < raw.size()) {
			char e = raw[++i];
			switch (e) {
			case 'n': out += '\n'; break;
			case 't': out += '\t'; break;
			case 'r': out += '\r'; break;
			case '0': out += '\0'; break;
			case 'a': out += '\a'; break;
			case 'b': out += '\b'; break;
			case 'f': out += '\f'; break;
			case 'v': out += '\v'; break;
			case 'x':
				if (i + 2 < raw.size()) {
					out += static_cast<char>(HexValue(raw[i + 1]) * 16 + HexValue(raw[i + 2]));
					i += 2;
				}
				break;
			case 'u': {
				unsigned long code = 0;
				std::size_t at = i + 2;
				while (at < raw.size() && raw[at] != '}') {
					code = code * 16 + HexValue(raw[at]);
					at++;
				}
				AppendUtf8(out, code);
				i = at;
				break;
			}
			default:  out += e;    break;
			}
		}
		else {
			out += raw[i];
		}
	}
	return out;
}

class Expression {
public:
	int line;
	int column;
	const Type* type = nullptr;
	Expression(int l, int c) : line(l), column(c) {

	}
	virtual ~Expression() = default;
	virtual std::string ToString() const = 0;
	virtual ExpressionPointer Clone(const TypeBindings& bindings) const = 0;
};

inline ExpressionPointer CloneExpr(const ExpressionPointer& expr, const TypeBindings& bindings)
{
	if (!expr) return nullptr;
	return expr->Clone(bindings);
}

inline std::vector<ExpressionPointer> CloneExprs(
	const std::vector<ExpressionPointer>& list,
	const TypeBindings& bindings)
{
	std::vector<ExpressionPointer> copy;
	copy.reserve(list.size());
	for (const auto& item : list)
		copy.push_back(CloneExpr(item, bindings));
	return copy;
}

class IntExpr : public Expression {
public:
	long long value;
	IntExpr(long long v, int l, int c) : Expression(l, c), value(v) {}
	OVERRIDE__TO_STRING__FUNCTION{
		return std::to_string(value);
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<IntExpr>(value, line, column);
	}
};

class FloatExpr : public Expression {
public:
	double value;
	FloatExpr(double v, int l, int c) : Expression(l, c), value(v) {}
	OVERRIDE__TO_STRING__FUNCTION{
		std::ostringstream out;
	out << value;
	return out.str();
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<FloatExpr>(value, line, column);
	}
};

class BoolExpr : public Expression {
public:
	bool value;
	BoolExpr(bool v, int l, int c) : Expression(l, c), value(v) {

	}
	OVERRIDE__TO_STRING__FUNCTION{
		return value ? "true" : "false";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<BoolExpr>(value, line, column);
	}
};

class NullExpr : public Expression {
public:
	NullExpr(int l, int c) : Expression(l, c) {

	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "null";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<NullExpr>(line, column);
	}
};

class StringExpr : public Expression {
public:
	std::string text;
	StringExpr(std::string t, int l, int c) : Expression(l, c), text(std::move(t)) {

	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "\"" + text + "\"";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<StringExpr>(text, line, column);
	}
};

class TypeExpr : public Expression {
public:
	std::string typeName;
	TypeExpr(std::string t, int l, int c) : Expression(l, c), typeName(std::move(t)) {

	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(type " + typeName + ")";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<TypeExpr>(SubstituteType(typeName, bindings), line, column);
	}
};

class EnumValueExpr : public Expression {
public:
        std::string typeName;
        std::string member;
        long long value;
        EnumValueExpr(std::string t, std::string m, long long v, int l, int c)
                : Expression(l, c), typeName(std::move(t)), member(std::move(m)), value(v) {

        }
        OVERRIDE__TO_STRING__FUNCTION{
                return typeName + "." + member;
        }
                OVERRIDE__CLONE__EXPR{
                        return std::make_unique<EnumValueExpr>(typeName, member, value, line, column);
        }
};

class IdentExpr : public Expression {
public:
	std::string name;
	int symbolId = -1;
	bool isGlobal = false;
	const NativeConstant* constant = nullptr;
	const FunctionSymbol* function = nullptr;
	IdentExpr(std::string n, int l, int c) : Expression(l, c), name(std::move(n)) {

	}
	OVERRIDE__TO_STRING__FUNCTION{
		return name;
	}
		OVERRIDE__CLONE__EXPR{
			auto found = bindings.find(name);
			if (found != bindings.end())
				return std::make_unique<TypeExpr>(found->second, line, column);
			return std::make_unique<IdentExpr>(name, line, column);
	}
};

class UnaryExpr : public Expression {
public:
	std::string op;
	ExpressionPointer operand;
	const FunctionSymbol* userOperator = nullptr;
	bool isValidation = false;
	UnaryExpr(std::string o, ExpressionPointer e, int l, int c) :
		Expression(l, c), op(std::move(o)), operand(std::move(e)) {

	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(" + op + " " + operand->ToString() + ")";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<UnaryExpr>(op, CloneExpr(operand, bindings), line, column);
	}
};

class BinaryExpr : public Expression {
public:
	std::string op;
	ExpressionPointer left;
	ExpressionPointer right;
	const FunctionSymbol* userOperator = nullptr;
	bool negated = false;
	bool identity = false;
	BinaryExpr(std::string o, ExpressionPointer a, ExpressionPointer b, int l, int c)
		: Expression(l, c), op(std::move(o)), left(std::move(a)), right(std::move(b)) {
	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(" + op + " " + left->ToString() + " " + right->ToString() + ")";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<BinaryExpr>(
				op,
				CloneExpr(left, bindings),
				CloneExpr(right, bindings),
				line,
				column
			);
	}
};

class TernaryExpr : public Expression {
public:
	ExpressionPointer condition;
	ExpressionPointer then_expr;
	ExpressionPointer else_expr;
	TernaryExpr(ExpressionPointer c, ExpressionPointer t, ExpressionPointer e, int l, int c_)
		: Expression(l, c_), condition(std::move(c)), then_expr(std::move(t)), else_expr(std::move(e)) {
	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(? " + condition->ToString() + " " + then_expr->ToString() + " " + else_expr->ToString() + ")";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<TernaryExpr>(
				CloneExpr(condition, bindings),
				CloneExpr(then_expr, bindings),
				CloneExpr(else_expr, bindings),
				line,
				column);
	}
};

class NullCoalesceExpr : public Expression {
public:
	ExpressionPointer left;
	ExpressionPointer right;
	NullCoalesceExpr(ExpressionPointer l, ExpressionPointer r, int l_, int c_)
		: Expression(l_, c_), left(std::move(l)), right(std::move(r)) {
	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(?? " + left->ToString() + " " + right->ToString() + ")";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<NullCoalesceExpr>(
				CloneExpr(left, bindings), CloneExpr(right, bindings), line, column);
	}
};

class NullAwareMemberExpr : public Expression {
public:
	ExpressionPointer object;
	std::string name;
	int fieldIndex = -1;
	bool isLibraryAccess = false;
	const NativeConstant* constant = nullptr;
	NullAwareMemberExpr(ExpressionPointer o, std::string n, int l, int c)
		: Expression(l, c), object(std::move(o)), name(std::move(n)) {
	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(?." + object->ToString() + " " + name + ")";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<NullAwareMemberExpr>(CloneExpr(object, bindings), name, line, column);
	}
};

//
//
//class CallExpr : public Expression {
//public:
//      ExpressionPointer callee;
//      std::vector<ExpressionPointer> args;
//      CallExpr(ExpressionPointer c, std::vector<ExpressionPointer> a, int l, int col)
//              : Expression(l, col), callee(std::move(c)), args(std::move(a)) {
//      }
//      OVERRIDE__TO_STRING__FUNCTION{
//              std::string s = "(call " + callee->ToString();
//              for (const auto& a : args) s += " " + a->ToString();
//              return s + ")";
//      }
//};

class IndexExpr : public Expression {
public:
	ExpressionPointer object;
	ExpressionPointer index;
	const FunctionSymbol* userOperator = nullptr;
	IndexExpr(ExpressionPointer o, ExpressionPointer i, int l, int c)
		: Expression(l, c), object(std::move(o)), index(std::move(i)) {
	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(index " + object->ToString() + " " + index->ToString() + ")";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<IndexExpr>(
				CloneExpr(object, bindings),
				CloneExpr(index, bindings),
				line, column
			);
	}
};


class Statement {
public:
	int line;
	int column;
	std::string file;
	Statement(int l, int c) : line(l), column(c) {}
	virtual ~Statement() = default;
	virtual std::string ToString() const = 0;
	virtual StatementPointer Clone(const TypeBindings& bindings) const = 0;
};

inline StatementPointer CloneStmt(const StatementPointer& stmt, const TypeBindings& bindings)
{
	if (!stmt) return nullptr;
	return stmt->Clone(bindings);
}

inline std::vector<StatementPointer> CloneStmts(
	const std::vector<StatementPointer>& list,
	const TypeBindings& bindings)
{
	std::vector<StatementPointer> copy;
	copy.reserve(list.size());
	for (const auto& item : list)
		copy.push_back(CloneStmt(item, bindings));
	return copy;
}


class VarDeclStatement : public Statement {
public:
	bool isMutable;
	bool isRef = false;
	std::string name;
	std::string typeName;
	ExpressionPointer init;
	const Type* resolvedType = nullptr;
	int symbolId = -1;
	VarDeclStatement(bool m, std::string n, std::string t, ExpressionPointer i, int l, int c)
		: Statement(l, c),
		isMutable(m),
		name(std::move(n)),
		typeName(std::move(t)),
		init(std::move(i))
	{
	}
	OVERRIDE__TO_STRING__FUNCTION{
		std::string s = std::string("(") + (isRef ? "ref " : "") + (isMutable ? "var" : "let") + " " + name;
		if (!typeName.empty()) s += ":" + typeName;
		if (init) s += " " + init->ToString();
		return s + ")";
	}
		OVERRIDE__CLONE__STMT{
			auto copy = std::make_unique<VarDeclStatement>(
				isMutable,
				name,
				SubstituteType(typeName, bindings),
				CloneExpr(init, bindings),
				line,
				column
			);
			copy->isRef = isRef;
			return copy;
	}
};

class ExprStatement : public Statement {
public:
	ExpressionPointer expr;
	ExprStatement(ExpressionPointer e, int l, int c) : Statement(l, c), expr(std::move(e)) {}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(expr " + expr->ToString() + ")";
	}
		OVERRIDE__CLONE__STMT{
			return std::make_unique<ExprStatement>(CloneExpr(expr, bindings), line, column);
	}
};

class AssignStatement : public Statement {
public:
	std::string op;
	ExpressionPointer target;
	ExpressionPointer value;
	const FunctionSymbol* userOperator = nullptr;
	bool rebind = false;
	AssignStatement(std::string o, ExpressionPointer t, ExpressionPointer v, int l, int c)
		: Statement(l, c), op(std::move(o)), target(std::move(t)), value(std::move(v)) {
	}
	OVERRIDE__TO_STRING__FUNCTION{
		std::string s = "(" + op + " " + target->ToString();
		if (value) s += " " + value->ToString();
		return s + ")";
	}
		OVERRIDE__CLONE__STMT{
			return std::make_unique<AssignStatement>(
				op,
				CloneExpr(target, bindings),
				CloneExpr(value, bindings),
				line,
				column
			);
	}
};

class BlockStatement : public Statement {
public:
	std::vector<StatementPointer> statements;
	BlockStatement(std::vector<StatementPointer> s, int l, int c)
		: Statement(l, c), statements(std::move(s)) {

	}
	OVERRIDE__TO_STRING__FUNCTION{
		std::stringstream ss;
		ss << "(block";
		for (const auto& stmt : statements) {
			ss << " " << stmt->ToString();
		}
		ss << ")";
		return ss.str();
	}
		OVERRIDE__CLONE__STMT{
			return std::make_unique<BlockStatement>(CloneStmts(statements, bindings), line, column);
	}
};

class IfStatement : public Statement {
public:
	ExpressionPointer condition;
	StatementPointer thenBranch;
	StatementPointer elseBranch;
	int staticResult = -1;
	std::string contract;
	bool placed = false;
	IfStatement(
		ExpressionPointer cond,
		StatementPointer then,
		StatementPointer Else,
		int l,
		int c)
		: Statement(l, c),
		condition(std::move(cond)),
		thenBranch(std::move(then)),
		elseBranch(std::move(Else))
	{
	}

	OVERRIDE__TO_STRING__FUNCTION{
	std::string s = "(" + (contract.empty() ? std::string("if") : contract) + " " + condition->ToString()
		+ " " + thenBranch->ToString();
	if (elseBranch) s += " " + elseBranch->ToString();
	return s + ")";
	}

		OVERRIDE__CLONE__STMT{
			auto copy = std::make_unique<IfStatement>(
				CloneExpr(condition, bindings),
				CloneStmt(thenBranch, bindings),
				CloneStmt(elseBranch, bindings),
				line,
				column
			);
			copy->contract = contract;
			copy->placed = placed;
			return copy;
	}
};

class WhileStatement : public Statement {
public:
	ExpressionPointer condition;
	StatementPointer body;

	WhileStatement(ExpressionPointer cond, StatementPointer Body, int l, int c)
		: Statement(l, c), condition(std::move(cond)), body(std::move(Body)) {
	}

	OVERRIDE__TO_STRING__FUNCTION{
	return "(while " + condition->ToString()
		+ " " + body->ToString() + ")";
	}

		OVERRIDE__CLONE__STMT{
			return std::make_unique<WhileStatement>(
				CloneExpr(condition, bindings), CloneStmt(body, bindings), line, column);
	}
};

class BreakStatement : public Statement {
public:
	BreakStatement(int l, int c) : Statement(l, c) {
	}

	OVERRIDE__TO_STRING__FUNCTION{
		return "(break)";
	}

		OVERRIDE__CLONE__STMT{
			return std::make_unique<BreakStatement>(line, column);
	}
};

struct CatchClause {
        std::string name;
        std::string typeName;
        int symbolId = -1;
        const Type* type = nullptr;
        StatementPointer body;
        int line = 0;
        int column = 0;
};

class TryStatement : public Statement {
public:
        StatementPointer tryBody;
        std::vector<CatchClause> catches;
        StatementPointer finallyBody;
        TryStatement(StatementPointer t, std::vector<CatchClause> c, StatementPointer f, int l, int c_)
                : Statement(l, c_), tryBody(std::move(t)), catches(std::move(c)), finallyBody(std::move(f)) {
        }
        OVERRIDE__TO_STRING__FUNCTION{
                std::string s = "(try " + tryBody->ToString();
                for (const CatchClause& clause : catches)
                        s += " (catch " + (clause.typeName.empty() ? std::string("*") : clause.typeName)
                        + " " + clause.name + " " + clause.body->ToString() + ")";
                if (finallyBody) s += " (finally " + finallyBody->ToString() + ")";
                return s + ")";
        }
                OVERRIDE__CLONE__STMT{
                        std::vector<CatchClause> copied;
                        for (const CatchClause& clause : catches) {
                                CatchClause copy;
                                copy.name = clause.name;
                                copy.typeName = SubstituteType(clause.typeName, bindings);
                                copy.body = CloneStmt(clause.body, bindings);
                                copy.line = clause.line;
                                copy.column = clause.column;
                                copied.push_back(std::move(copy));
                        }
                        return std::make_unique<TryStatement>(
                                CloneStmt(tryBody, bindings),
                                std::move(copied),
                                CloneStmt(finallyBody, bindings),
                                line,
                                column
                        );
        }
};

class ThrowStatement : public Statement {
public:
        ExpressionPointer value;
        ThrowStatement(ExpressionPointer v, int l, int c)
                : Statement(l, c), value(std::move(v)) {
        }
        OVERRIDE__TO_STRING__FUNCTION{
                return "(throw " + value->ToString() + ")";
        }
                OVERRIDE__CLONE__STMT{
                        return std::make_unique<ThrowStatement>(CloneExpr(value, bindings), line, column);
        }
};

class ContinueStatement : public Statement {
public:
	ContinueStatement(int l, int c) : Statement(l, c) {
	}

	OVERRIDE__TO_STRING__FUNCTION{
		return "(continue)";
	}

		OVERRIDE__CLONE__STMT{
			return std::make_unique<ContinueStatement>(line, column);
	}
};

struct Parameter {
	std::string name;
	std::string typeName;
	int symbolId = -1;
	bool isRef = false;
};

class FunctionStatement : public Statement {
public:
	std::string name;
	std::vector<std::string> typeParams;
	std::vector<Parameter> params;
	std::string returnType;
	StatementPointer body;
	bool isNative;
	bool isPrivate = false;
	bool isValidation = false;
	std::string location;
	int selfId = -1;
	const FunctionSymbol* symbol = nullptr;
	FunctionStatement(
		std::string n,
		std::vector<Parameter> p,
		std::string r,
		StatementPointer b,
		bool native,
		int l,
		int c)
		: Statement(l, c), name(std::move(n)), params(std::move(p)),
		returnType(std::move(r)), body(std::move(b)), isNative(native) {

	}

	OVERRIDE__TO_STRING__FUNCTION{
		std::string s = std::string("(") + (isPrivate ? "private " : "") +
				(isNative ? "native-fn " : "fn ") + name;
		if (!typeParams.empty()) {
			s += "<";
			for (std::size_t i = 0; i < typeParams.size(); i++)
				s += (i ? "," : "") + typeParams[i];
			s += ">";
		}
		s += " (";
		for (std::size_t i = 0; i < params.size(); i++) {
			if (i > 0) s += " ";
			s += (params[i].isRef ? "ref " : "") + params[i].name + ":" + params[i].typeName;
		}
		s += ") -> " + returnType;
		if (body) s += " " + body->ToString();
		return s + ")";
	}

		OVERRIDE__CLONE__STMT{
			std::vector<Parameter> copied;
			for (const Parameter& p : params)
				copied.push_back({ p.name, SubstituteType(p.typeName, bindings), -1, p.isRef });

			auto copy = std::make_unique<FunctionStatement>(
				name,
				std::move(copied),
				SubstituteType(returnType, bindings),
				CloneStmt(body, bindings),
				isNative,
				line,
				column
			);
			copy->isPrivate = isPrivate;
			return copy;
	}
};

class ReturnStatement : public Statement {
public:
	ExpressionPointer value;
	ReturnStatement(ExpressionPointer v, int l, int c)
		: Statement(l, c), value(std::move(v))
	{
	}
	OVERRIDE__TO_STRING__FUNCTION{
		std::string s = "(return";
		if (value) s += " " + value->ToString();
		return s + ")";
	}
		OVERRIDE__CLONE__STMT{
			return std::make_unique<ReturnStatement>(CloneExpr(value, bindings), line, column);
	}
};

class ForRange : public Statement {
public:
	std::string name;
	int symbolId = -1;
	ExpressionPointer start;
	ExpressionPointer end;
	StatementPointer body;
	ForRange(
		std::string n,
		ExpressionPointer s,
		ExpressionPointer e,
		StatementPointer b,
		int l,
		int c) :
		Statement(l, c),
		name(std::move(n)),
		start(std::move(s)),
		end(std::move(e)),
		body(std::move(b)) {
	}

	OVERRIDE__TO_STRING__FUNCTION{
	std::string s = "(for-range " + name
		+ " " + start->ToString()
		+ (end ? " " + end->ToString() : std::string())
		+ " " + body->ToString();
	return s + ")";
	}

		OVERRIDE__CLONE__STMT{
			return std::make_unique<ForRange>(
				name,
				CloneExpr(start, bindings),
				CloneExpr(end, bindings),
				CloneStmt(body, bindings),
				line,
				column
			);
	}
};

class ForStatement : public Statement {
public:
	StatementPointer init;
	ExpressionPointer condition;
	StatementPointer step;
	StatementPointer body;

	ForStatement(
		StatementPointer init,
		ExpressionPointer condition,
		StatementPointer step,
		StatementPointer body,
		int l, int c
	)
		: Statement(l, c),
		init(std::move(init)),
		condition(std::move(condition)),
		step(std::move(step)),
		body(std::move(body)) {
	}

	OVERRIDE__TO_STRING__FUNCTION{
		return "(for " + init->ToString()
			+ " " + condition->ToString()
			+ " " + step->ToString()
			+ " " + body->ToString() + ")";
	}

		OVERRIDE__CLONE__STMT{
			return std::make_unique<ForStatement>(
				CloneStmt(init, bindings),
				CloneExpr(condition, bindings),
				CloneStmt(step, bindings),
				CloneStmt(body, bindings),
				line, column
			);
	}
};

class ArrayExpr : public Expression {
public:
	std::vector<ExpressionPointer> elements;
	ArrayExpr(std::vector<ExpressionPointer> elems, int l, int c)
		: Expression(l, c), elements(std::move(elems)) {
	}
	OVERRIDE__TO_STRING__FUNCTION{
		std::string s = "(array";
		for (const auto& e : elements) s += " " + e->ToString();
		return s + ")";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<ArrayExpr>(CloneExprs(elements, bindings), line, column);
	}
};

struct NamedFieldInit {
	std::string name;
	ExpressionPointer value;
	int line = 0;
	int column = 0;
};

class StructLiteralExpr : public Expression {
public:
	std::string typeName;
	std::vector<NamedFieldInit> fields;
	StructLiteralExpr(std::string t, std::vector<NamedFieldInit> f, int l, int c)
		: Expression(l, c), typeName(std::move(t)), fields(std::move(f)) {
	}
	OVERRIDE__TO_STRING__FUNCTION{
		std::string s = "(Struct " + typeName;
		for (const auto& f : fields) s += " " + f.name + ":" + f.value->ToString();
		return s + ")";
	}
		OVERRIDE__CLONE__EXPR{
			std::vector<NamedFieldInit> copied;
			for (const NamedFieldInit& f : fields)
				copied.push_back({ f.name, CloneExpr(f.value, bindings), f.line, f.column });
			return std::make_unique<StructLiteralExpr>(
				SubstituteType(typeName, bindings),
				std::move(copied),
				line,
				column
			);
	}
};

class CallExpr : public Expression {
public:
	ExpressionPointer callee;
	std::vector<ExpressionPointer> args;
	std::vector<std::string> typeArgs;
	bool isPrivate = false;
	const FunctionSymbol* target = nullptr;
	const Type* constructs = nullptr;
	std::string arrayMethod;
	std::string stringMethod;
	std::string builtin;
	const FunctionSymbol* elementEquals = nullptr;
	const Type* indirect = nullptr;
	CallExpr(ExpressionPointer c, std::vector<ExpressionPointer> a,
			 std::vector<std::string> ta, int l, int col)
		: Expression(l, col), callee(std::move(c)), args(std::move(a)), typeArgs(std::move(ta)) {
	}
	OVERRIDE__TO_STRING__FUNCTION{
		std::string s = "(call " + callee->ToString();
		if (!typeArgs.empty()) {
			s += "<";
			for (std::size_t i = 0; i < typeArgs.size(); i++)
				s += (i ? "," : "") + typeArgs[i];
			s += ">";
		}
		for (const auto& a : args)
			s += " " + a->ToString();
		return s + ")";
	}
		OVERRIDE__CLONE__EXPR{
			ExpressionPointer newCallee;
			if (auto* ident = dynamic_cast<IdentExpr*>(callee.get())) {
				auto found = bindings.find(ident->name);
				newCallee = std::make_unique<IdentExpr>(
					found != bindings.end() ? found->second : ident->name,
					ident->line,
					ident->column
				);
			}
			else
				newCallee = CloneExpr(callee, bindings);

			std::vector<std::string> newTypeArgs;
			for (const std::string& arg : typeArgs)
				newTypeArgs.push_back(SubstituteType(arg, bindings));

			auto copy = std::make_unique<CallExpr>(
				std::move(newCallee),
				CloneExprs(args, bindings),
				std::move(newTypeArgs),
				line,
				column
			);
			copy->isPrivate = isPrivate;
			return copy;
	}
};

class MemberExpr : public Expression {
public:
	ExpressionPointer object;
	std::string name;
	int fieldIndex = -1;
	bool isLibraryAccess = false;
	const NativeConstant* constant = nullptr;
	MemberExpr(
		ExpressionPointer o,
		std::string n,
		int l,
		int c
	)
		: Expression(l, c),
		object(std::move(o)),
		name(std::move(n))
	{
	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(member " + object->ToString() + " " + name + ")";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<MemberExpr>(CloneExpr(object, bindings), name, line, column);
	}
};

class CastExpr : public Expression {
public:
	ExpressionPointer expr;
	std::string typeName;
	bool isImplicit = false;
	CastExpr(ExpressionPointer e,
			 std::string t,
			 int l,
			 int c
	)
		: Expression(l, c),
		expr(std::move(e)),
		typeName(std::move(t)) {
	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(as " + expr->ToString() + " " + typeName + ")";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<CastExpr>(
				CloneExpr(expr, bindings),
				SubstituteType(typeName, bindings),
				line,
				column);
	}
};

class InterpolatedExpr : public Expression {
public:
	std::vector<std::string> parts;
	std::vector<ExpressionPointer> exprs;
	std::vector<const FunctionSymbol*> converters;
	InterpolatedExpr(
		std::vector<std::string> p,
		std::vector<ExpressionPointer> e,
		int l,
		int c)
		: Expression(l, c), parts(std::move(p)), exprs(std::move(e)) {
	}
	OVERRIDE__TO_STRING__FUNCTION{
		std::string s = "(interp";
		for (std::size_t i = 0; i < parts.size(); i++) {
			if (!parts[i].empty()) s += " \"" + parts[i] + "\"";
			if (i < exprs.size()) s += " " + exprs[i]->ToString();
		}
		return s + ")";
	}
		OVERRIDE__CLONE__EXPR{
			return std::make_unique<InterpolatedExpr>(parts, CloneExprs(exprs, bindings), line, column);
	}
};

class ImportStatement : public Statement {
public:
	std::string path;
	bool isUserModule = false;
	bool isCpp = false;
	bool isSystemHeader = false;
	ImportStatement(std::string p, int l, int c) : Statement(l, c), path(std::move(p)) {}
	OVERRIDE__TO_STRING__FUNCTION{
		if (isCpp)
			return isSystemHeader ? "(import-cpp <" + path + ">)" : "(import-cpp \"" + path + "\")";
		return "(import \"" + path + "\")";
	}
		OVERRIDE__CLONE__STMT{
			auto copy = std::make_unique<ImportStatement>(path, line, column);
			copy->isUserModule = isUserModule;
			copy->isCpp = isCpp;
			copy->isSystemHeader = isSystemHeader;
			return copy;
	}
};

struct Field {
	bool isMutable;
	bool isPrivate;
	std::string name;
	std::string typeName;
	ExpressionPointer init;
	int line = 0;
	int column = 0;
};

class TypeDeclStatement : public Statement {
public:
	bool isClass;
        bool isNative = false;
	std::string name;
	std::vector<Field> fields;
	std::vector<StatementPointer> methods;
	TypeDeclStatement(
		bool c,
		std::string n,
		std::vector<Field> f,
		std::vector<StatementPointer> m,
		int l,
		int col)
		: Statement(l, col),
		isClass(c),
		name(std::move(n)),
		fields(std::move(f)),
		methods(std::move(m))
	{
	}
	OVERRIDE__TO_STRING__FUNCTION{
		std::string s = std::string(isClass ? "(Class " : "(Struct ") + name;
		for (const auto& f : fields) {
			s += std::string(" (field ") + (f.isPrivate ? "private " : "") +
				 (f.isMutable ? "var " : "let ") + f.name + ":" + f.typeName;
			if (f.init) s += " " + f.init->ToString();
			s += ")";
		}
		for (const auto& m : methods) s += " " + m->ToString();
		return s + ")";
	}
		OVERRIDE__CLONE__STMT{
			std::vector<Field> copiedFields;
			for (const Field& f : fields) {
				copiedFields.push_back(Field{
					f.isMutable,
					f.isPrivate,
					f.name,
					SubstituteType(f.typeName, bindings),
					CloneExpr(f.init, bindings),
					f.line,
					f.column
				});
			}
			return std::make_unique<TypeDeclStatement>(
				isClass,
				name,
				std::move(copiedFields),
				CloneStmts(methods, bindings),
				line,
				column
			);
	}
};

struct EnumMember {
        std::string name;
        bool hasValue = false;
        long long value = 0;
        int line = 0;
        int column = 0;
};

class EnumDeclStatement : public Statement {
public:
        bool isNative;
        std::string name;
        std::vector<EnumMember> members;
        EnumDeclStatement(
                bool n,
                std::string nm,
                std::vector<EnumMember> m,
                int l,
                int c)
                : Statement(l, c),
                isNative(n),
                name(std::move(nm)),
                members(std::move(m))
        {
        }
        OVERRIDE__TO_STRING__FUNCTION{
                std::string s = std::string(isNative ? "(native-Enum " : "(Enum ") + name;
                for (const auto& m : members) {
                        s += " " + m.name;
                        if (m.hasValue) s += "=" + std::to_string(m.value);
                }
                return s + ")";
        }
                OVERRIDE__CLONE__STMT{
                        return std::make_unique<EnumDeclStatement>(isNative, name, members, line, column);
        }
};

#endif // !AST_H