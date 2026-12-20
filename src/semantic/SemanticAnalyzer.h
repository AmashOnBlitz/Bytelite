#ifndef SEMANTICANALYZER_H
#define SEMANTICANALYZER_H
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "../diagnostics/Diagnostic.h"
#include "../frontend/Ast.h"
#include "../runtime/NativeRegistry.h"
#include "FunctionTable.h"
#include "Scope.h"
#include "TypeTable.h"

class SemanticAnalyzer {
public:
	SemanticAnalyzer(
		TypeTable& types,
		NativeRegistry& natives,
		FunctionTable& functions,
		DiagnosticList& diags,
		const std::string& file
	);

	void Analyze(std::vector<StatementPointer>& program);

private:
	void Error(int line, int column, const std::string& message);
	void Warning(int line, int column, const std::string& message);
	bool IsBorderType(const Type* type) const;
	std::string JoinCppHeaders() const;
	bool IsError(const Type* type) const {
		return type == mTypes.Error();
	}
	std::string TypeList(const std::vector<const Type*>& types) const;
	std::string ConversionHint(const Type* from, const Type* to) const;

	void PushScope();
	void PopScope();
	Scope& Current();

	bool KnownLibrary(const std::string& name) const;
	std::vector<std::string> LibraryNames() const;

	void DeclareImports(std::vector<StatementPointer>& program);
	void DeclareTypes(std::vector<StatementPointer>& program);
	void DeclareFields();
	void DeclareFunctions(std::vector<StatementPointer>& program);
	void DeclareFunction(FunctionStatement& function);
	bool CheckOperatorDecl(
		FunctionStatement& function,
		const std::vector<const Type*>& params,
		const Type* returnType
	);
	void DeclareGlobals(std::vector<StatementPointer>& program);
	void CheckClassInit();
	bool ContainsByValue(
		const Type* outer,
		const Type* wanted,
		int depth = 0
	) const;

	void CheckBodies(std::vector<StatementPointer>& program);
	void CheckFunctionBody(FunctionStatement& function, const Type* owner = nullptr);
	void DeclareMethod(FunctionStatement& function, const Type* type);
	void CheckTypeBodies(TypeDeclStatement& decl, const Type* type);
	void CheckStatement(Statement& stmt);
	void CheckBlock(BlockStatement& block);
	void CheckAssign(AssignStatement& assign);
	void CheckIf(IfStatement& stmt);
	void CollectNullChecks(
		const Expression& cond,
		std::vector<int>& whenTrue,
		std::vector<int>& whenFalse
	);
	std::set<int> Surviving(const std::set<int>& before) const;
	void CheckWhile(WhileStatement& stmt);
	void CheckFor(ForStatement& stmt);
	void CheckForRange(ForRange& stmt);
	void CheckReturn(ReturnStatement& stmt);
	bool IsPlaceExpr(Expression& expr) const;

	const Type* ResolveType(
		const std::string& name,
		int line,
		int column,
		bool allowVoid
	);
	void CheckVarDecl(VarDeclStatement& decl, SymbolKind kind);

	const Type* CheckExpr(
		ExpressionPointer& slot,
		const Type* expected = nullptr
	);
	const Type* CheckIdent(IdentExpr& ident);
	const Type* CheckUnary(UnaryExpr& unary);
	const Type* CheckBinary(BinaryExpr& binary);
	const Type* CheckUserOperator(
		BinaryExpr& binary,
		const Type* left,
		const Type* right
	);
	const Type* CheckCall(CallExpr& call);
	const Type* CallByName(
		CallExpr& call,
		const std::string& name,
		const std::string& library,
		const std::vector<const Type*>& argTypes,
		bool argsOk
	);
	const Type* CheckConstructor(
		CallExpr& call,
		const Type* type,
		bool argsOk);
	const Type* CheckArrayMethod(
		CallExpr& call,
		const Type* elementType,
		const std::vector<const Type*>& argTypes);
	const Type* CheckIndex(IndexExpr& index);
	const Type* CheckArray(ArrayExpr& array, const Type* expected);
	const Type* CheckMember(MemberExpr& member);
	const Type* CheckCast(CastExpr& cast);
	const Type* CheckInterpolated(InterpolatedExpr& interp);
	const Type* CheckTernary(TernaryExpr& ternary);
	const Type* CheckNullCoalesce(class NullCoalesceExpr& nc);
	const Type* CheckNullAwareMember(class NullAwareMemberExpr& nam);
	const Type* CheckStructLiteral(class StructLiteralExpr& sl);

	const Type* BinaryResult(
		const std::string& op,
		const Type* left,
		const Type* right
	) const;
	const FunctionSymbol* FindOperator(
		const std::string& name,
		const std::vector<const Type*>& args
	);
	std::vector<const FunctionSymbol*> VisibleFunctions(
		const std::string& name,
		const std::string& library
	) const;

	bool Coerce(ExpressionPointer& slot, const Type* wanted);
	void Widen(ExpressionPointer& slot);

private:
	TypeTable& mTypes;
	NativeRegistry& mNatives;
	FunctionTable& mFunctions;
	DiagnosticList& mDiags;
	std::string mFile;
	std::set<std::string> mImported;
	std::vector<std::unique_ptr<Scope>> mScopes;
	std::vector<std::pair<TypeDeclStatement*, const Type*>> mDeclaredTypes;
	int mNextSymbolId = 1;
	const Type* mCurrentType = nullptr;
	std::vector<std::string> mCppHeaders;
	const Type* mCurrentReturnType = nullptr;
	bool mInFunction = false;
	int mLoopDepth = 0;
	std::set<int> mAssigned;
	bool mReachable = true;
	bool mInAssignTarget = false;
	std::set<int> mNarrowed;
};
#endif