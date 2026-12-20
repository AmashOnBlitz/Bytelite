#ifndef AST_H
#define AST_H
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

class Type;
struct FunctionSymbol;
struct NativeConstant;
#define OVERRIDE__TO_STRING__FUNCTION std::string ToString() const override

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
};

using ExpressionPointer = std::unique_ptr<Expression>;

class IntExpr : public Expression {
public:
	long long value;
	IntExpr(long long v, int l, int c) : Expression(l, c), value(v) {}
	OVERRIDE__TO_STRING__FUNCTION{
		return std::to_string(value);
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
};

class BoolExpr : public Expression {
public:
	bool value;
	BoolExpr(bool v, int l, int c) : Expression(l, c), value(v) {

	}
	OVERRIDE__TO_STRING__FUNCTION{
		return value ? "true" : "false";
	}
};

class NullExpr : public Expression {
public:
	NullExpr(int l, int c) : Expression(l, c) {

	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "null";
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
};

class IdentExpr : public Expression {
public:
	std::string name;
	int symbolId = -1;
	bool isGlobal = false;
	const NativeConstant* constant = nullptr;
	IdentExpr(std::string n, int l, int c) : Expression(l, c), name(std::move(n)) {

	}
	OVERRIDE__TO_STRING__FUNCTION{
		return name; 
	}
};

class UnaryExpr : public Expression {
public:
	std::string op;
	ExpressionPointer operand;
	const FunctionSymbol* userOperator = nullptr;
	UnaryExpr(std::string o, ExpressionPointer e, int l, int c) :
		Expression(l, c), op(std::move(o)), operand(std::move(e)) {

	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(" + op + " " + operand->ToString() + ")";
	}
};

class BinaryExpr : public Expression {
public:
	std::string op;
	ExpressionPointer left;
	ExpressionPointer right;
	const FunctionSymbol* userOperator = nullptr;
	bool negated = false;
	BinaryExpr(std::string o, ExpressionPointer a, ExpressionPointer b, int l, int c)
		: Expression(l, c), op(std::move(o)), left(std::move(a)), right(std::move(b)) {
	}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(" + op + " " + left->ToString() + " " + right->ToString() + ")";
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
};


class Statement {
public:
	int line;
	int column;
	Statement(int l, int c) : line(l), column(c) {}
	virtual ~Statement() = default;
	virtual std::string ToString() const = 0;
};
using StatementPointer = std::unique_ptr<Statement>;


class VarDeclStatement : public Statement {
public:
	bool isMutable;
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
		std::string s = std::string("(") + (isMutable ? "var" : "let") + " " + name;
		if (!typeName.empty()) s += ":" + typeName;
		if (init) s += " " + init->ToString();
		return s + ")";
	}
};

class ExprStatement : public Statement {
public:
	ExpressionPointer expr;
	ExprStatement(ExpressionPointer e, int l, int c) : Statement(l, c), expr(std::move(e)) {}
	OVERRIDE__TO_STRING__FUNCTION{
		return "(expr " + expr->ToString() + ")"; 
	}
};

class AssignStatement : public Statement {
public:
	std::string op;
	ExpressionPointer target;
	ExpressionPointer value;
	const FunctionSymbol* userOperator = nullptr;
	AssignStatement(std::string o, ExpressionPointer t, ExpressionPointer v, int l, int c)
		: Statement(l, c), op(std::move(o)), target(std::move(t)), value(std::move(v)) {
	}
	OVERRIDE__TO_STRING__FUNCTION {
		std::string s = "(" + op + " " + target->ToString();
		if (value) s += " " + value->ToString();
		return s + ")";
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
};

class IfStatement : public Statement {
public:
	ExpressionPointer condition;
	StatementPointer thenBranch;
	StatementPointer elseBranch;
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
	std::string s = "(if " + condition->ToString()
		+ " " + thenBranch->ToString();
	if (elseBranch) s += " " + elseBranch->ToString();
	return s + ")";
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
};

class BreakStatement : public Statement {
public:
	BreakStatement(int l, int c) : Statement(l, c) {
	}

	OVERRIDE__TO_STRING__FUNCTION{
		return "(break)";
	}
};

class ContinueStatement : public Statement {
public:
	ContinueStatement(int l, int c) : Statement(l, c) {
	}

	OVERRIDE__TO_STRING__FUNCTION{
		return "(continue)";
	}
};

struct Parameter {
	std::string name;
	std::string typeName;
	int symbolId = -1;
};

class FunctionStatement : public Statement {
public:
	std::string name;
	std::vector<Parameter> params;
	std::string returnType;
	StatementPointer body;
	bool isNative;
	bool isPrivate = false;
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
				(isNative ? "native-fn " : "fn ") + name + " (";
		for (std::size_t i = 0; i < params.size(); i++) {
			if (i > 0) s += " ";
			s += params[i].name + ":" + params[i].typeName;
		}
		s += ") -> " + returnType;
		if (body) s += " " + body->ToString();
		return s + ")";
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
		+ " " + end->ToString()
		+ " " + body->ToString();
	return s + ")";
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
};

#endif // !AST_H