#ifndef SEMANTICANALYZER_H
#define SEMANTICANALYZER_H
#include <map>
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

struct GenericCandidate {
	FunctionSymbol symbol;
	FunctionStatement* generic = nullptr;
	TypeBindings bindings;
};

struct PendingInstance {
	StatementPointer function;
	int line = 0;
	int column = 0;
	std::string where;
	std::string file;
	std::string callerFile;
};

struct TypeOperand {
	const Type* type = nullptr;
	std::string category;
};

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
	void EnterFile(const Statement& stmt);
	std::string FrozenArray(const Expression* value);
	bool IsBorderType(const Type* type) const;
        bool IsNativeStructType(const Type* type) const;
	bool CanPassByRef(const Type* type) const;
        bool IsNativeEnumType(const Type* type) const;
        bool IsNativeStructField(const Type* type) const;
	std::string JoinCppHeaders() const;
        void WarnNarrowNative(const FunctionStatement& function);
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
        void DeclareEnums(std::vector<StatementPointer>& program);
	void DeclareTypes(std::vector<StatementPointer>& program);
	void DeclareFields();
	void DeclareFunctions(std::vector<StatementPointer>& program);
	void DeclareFunction(FunctionStatement& function);
	void DeclareGeneric(FunctionStatement& function);
	bool Deduce(
		CallExpr& call,
		FunctionStatement& generic,
		const std::vector<const Type*>& argTypes,
		GenericCandidate& out,
		std::string& why
	);
	bool Unify(
		const std::string& pattern,
		const Type* actual,
		const std::vector<std::string>& typeParams,
		const std::set<std::string>& fixed,
		TypeBindings& bindings,
		std::map<std::string, std::size_t>& origin,
		std::size_t argIndex,
		std::string& why,
		bool nested = false
	);
	bool IsNativeSpelling(
		const std::string& name,
		const std::vector<std::string>& typeParams
	) const;
	void WarnUnusedTypeParams(const FunctionStatement& function);
	const FunctionSymbol* Realize(GenericCandidate& candidate, int line, int column);
	const FunctionSymbol* RealizeNative(GenericCandidate& candidate);
	void DrainInstances(std::vector<StatementPointer>& program);
	std::string GenericSignature(const FunctionStatement& generic) const;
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
	void CheckContract(IfStatement& stmt);
	void PlaceContracts(FunctionStatement& function);
	void CollectNullChecks(
		const Expression& cond,
		std::vector<int>& whenTrue,
		std::vector<int>& whenFalse
	);
	void CollectWrites(const Statement* stmt, std::set<std::string>& out) const;
	void CollectWrites(const Expression* expr, std::set<std::string>& out) const;
	void DropNarrowing(const std::set<std::string>& names);
	std::set<int> Surviving(const std::set<int>& before) const;
	void CheckWhile(WhileStatement& stmt);
	void CheckFor(ForStatement& stmt);
	void CheckForRange(ForRange& stmt);
	void CheckReturn(ReturnStatement& stmt);
        void CheckTry(TryStatement& stmt);
        void CheckThrow(ThrowStatement& stmt);
	bool IsPlaceExpr(Expression& expr) const;

	const Type* ResolveType(
		const std::string& name,
		int line,
		int column,
		bool allowVoid
	);
	void CheckVarDecl(VarDeclStatement& decl, SymbolKind kind);
	const Type* CheckRefVariable(VarDeclStatement& decl, const Type* declared);

	const Type* CheckExpr(
		ExpressionPointer& slot,
		const Type* expected = nullptr
	);
	const Type* CheckIdent(IdentExpr& ident, const Type* expected);
	const FunctionSymbol* FunctionOfType(const std::string& name, const Type* wanted) const;
	const Type* FunctionHint(const CallExpr& call, std::size_t index);
	const Type* CheckUnary(UnaryExpr& unary);
	const Type* CheckBinary(BinaryExpr& binary);
	const Type* CheckUserOperator(
		BinaryExpr& binary,
		const Type* left,
		const Type* right
	);
	const Type* CheckCall(CallExpr& call);
	bool CheckRefArgument(CallExpr& call, const FunctionSymbol& function, std::size_t index);
	const Type* CheckIndirectCall(CallExpr& call, const Type* calleeType, bool argsOk);
	bool CheckIsRef(CallExpr& call, bool& answer);
	const Symbol* RefReceiver(const Expression& expr, const std::string& method);
	bool CheckStorage(ExpressionPointer& slot);
	bool IsWritablePlace(const Expression& place);
	bool ThroughLetObject(const Expression& place);
	bool InLetArray(const Expression& place);
	void CheckRebind(IdentExpr& ref, ExpressionPointer& target, int line, int column, const std::string& op);
	void CheckPointAssign(AssignStatement& assign);
	const Type* CheckIdentity(BinaryExpr& binary, bool viaPointsTo);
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
	const Type* CheckStringMethod(
		CallExpr& call,
		const std::vector<const Type*>& argTypes,
		bool argsOk
	);
	const Type* CheckBuiltin(
		CallExpr& call,
		const std::string& name,
		const std::vector<const Type*>& argTypes,
		bool argsOk,
		bool hasOwn
	);
	bool CanCompare(const Type* type, const FunctionSymbol*& equals);
	bool TextConverter(const Type* type, const FunctionSymbol*& converter);
		bool HasMessageField(const Type* type) const;
	const Type* CheckIndex(IndexExpr& index);
	const Type* CheckArray(ArrayExpr& array, const Type* expected);
	const Type* CheckMember(MemberExpr& member);
        const Type* TryEnumValue(ExpressionPointer& slot, MemberExpr& member);
	const Type* CheckCast(CastExpr& cast);
	const Type* CheckInterpolated(InterpolatedExpr& interp);
	const Type* CheckTernary(TernaryExpr& ternary);
	const Type* CheckNullCoalesce(class NullCoalesceExpr& nc);
	const Type* CheckNullAwareMember(class NullAwareMemberExpr& nam);
	const Type* CheckStructLiteral(class StructLiteralExpr& sl);
        const Type* CheckEnumValue(class EnumValueExpr& value);
	const Type* CheckTypeExpr(TypeExpr& expr);

	std::string UnknownTypeText(const std::string& name);
	bool CategoryHolds(const std::string& category, const Type* type) const;
	bool LooksLikeType(const Expression& expr);
	bool IsTypeTest(const Expression& expr);
	bool ReadTypeOperand(const Expression& expr, TypeOperand& out);
	bool EvalTypeTest(const Expression& expr, bool& result);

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
	std::string mEntryFile;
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
	bool mInInvariant = false;
	bool mHasEnsure = false;
	int mContractDepth = 0;
	const Statement* mFinalReturn = nullptr;
	std::set<int> mNarrowed;
	std::map<std::string, std::vector<FunctionStatement*>> mGenerics;
	std::vector<PendingInstance> mPending;
	std::string mInstanceNote;
	int mInstanceCount = 0;
};
#endif