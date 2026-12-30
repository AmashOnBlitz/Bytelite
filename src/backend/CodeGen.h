#ifndef CODEGEN_H
#define CODEGEN_H
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/DebugInfoMetadata.h>
#include <llvm/IR/DIBuilder.h>
#include "../diagnostics/Diagnostic.h"
#include "../frontend/Ast.h"
#include "../semantic/FunctionTable.h"
#include "../semantic/TypeTable.h"

class CodeGen {
public:
	CodeGen(TypeTable& types, DiagnosticList& diags, const std::string& file, bool debug, bool validate = false);

	bool Generate(std::vector<StatementPointer>& program);
	bool GenerateForModule(std::vector<StatementPointer>& program);
	std::unique_ptr<llvm::Module> TakeModule();

	void ConfigureSplit(
		const std::string& ownerFile,
		bool isEntry,
		const std::vector<std::string>& initNames,
		const std::string& ownInitName);

private:
	struct CodegenError {};
	struct LoopTargets {
		llvm::BasicBlock* continueTo;
		llvm::BasicBlock* breakTo;
	};

	[[noreturn]] void Unsupported(int line, int column, const std::string& what);
	llvm::Type* LowerType(const Type* type, int line, int column);
        llvm::Type* BorderType(const Type* type, int line, int column);
	llvm::StructType* StructFor(const Type* type, int line, int column);
	llvm::StructType* ArrayHeader();
	llvm::Value* SizeOf(llvm::Type* type);
	llvm::Value* NewArray(llvm::Type* element, llvm::Value* count);
	llvm::Value* ArrayLength(llvm::Value* array);
	llvm::Value* ArrayDataPtr(llvm::Value* array);
	llvm::Value* ArrayElementSize(const Type* element, int line, int column);
	llvm::Value* ArrayMethod(
		const std::string& name,
		llvm::Value* array,
		const std::vector<llvm::Value*>& args,
		const Type* elementType,
		int line,
		int column);
	llvm::Value* RuntimeCall(
		const std::string& name,
		llvm::Type* result,
		const std::vector<llvm::Value*>& args
	);
	llvm::Value* StringMethod(const CallExpr& call);
	llvm::Value* EmitBuiltin(const CallExpr& call);
	llvm::Value* SearchArray(const CallExpr& call);
	llvm::Value* ValuesEqual(
		llvm::Value* left,
		llvm::Value* right,
		const Type* type,
		const FunctionSymbol* equals,
		int line,
		int column
	);
	llvm::Value* ValueText(
		llvm::Value* value,
		const Type* type,
		const FunctionSymbol* converter,
		int line,
		int column
	);
		llvm::Value* MessageOf(
				const Type* type,
				llvm::Value* value,
				int line,
				int column
		);
	llvm::Value* ArrayText(
		llvm::Value* array,
		const Type* type,
		const FunctionSymbol* converter,
		int line,
		int column
	);
	bool NeedsCopy(const Type* type) const;
	llvm::Value* CopyValue(llvm::Value* value, const Type* type, int line, int column);
	llvm::Function* CopyFunction(const Type* type, int line, int column);

	llvm::Function* FunctionFor(const FunctionSymbol& symbol, int line, int column);
	llvm::FunctionType* FunctionTypeFor(const Type* type, int line, int column);
	llvm::FunctionCallee RuntimeFunction(
		const std::string& name,
		llvm::Type* result,
		const std::vector<llvm::Type*>& params
	);
	llvm::Constant* StringConstant(const std::string& text);
	llvm::Value* ZeroValue(const Type* type, int line, int column);
	llvm::Value* WrapNullable(const Type* nullableType, llvm::Value* value, int line, int column);
	void StoreLine(int line);
	void SetLoc(int line, int column);
	llvm::FunctionCallee PanicFunction();
	llvm::BasicBlock* Block(const std::string& name);
	llvm::AllocaInst* EntryAlloca(llvm::Type* type, const std::string& name);
	bool Terminated() const;
	bool Reachable(const llvm::BasicBlock* target) const;

	bool GenerateImpl(std::vector<StatementPointer>& program);
	bool Owns(const Statement& statement) const;
	void DeclareProgram(std::vector<StatementPointer>& program);
	void EmitGlobals(std::vector<StatementPointer>& program);
	void EmitFunction(FunctionStatement& function);
	void EmitEntry(std::vector<StatementPointer>& program);

	void EmitStatement(const Statement& stmt);
	void EmitBlock(const BlockStatement& block);
	void EmitVarDecl(const VarDeclStatement& decl);
	void EmitAssign(const AssignStatement& assign);
	void EmitCheckedAssign(const AssignStatement& assign);
	void EmitInvariant(const Type* type, llvm::Value* value);
	void EmitExitCheck();
	void EmitIf(const IfStatement& stmt);
	void EmitWhile(const WhileStatement& stmt);
	void EmitFor(const ForStatement& stmt);
	void EmitForRange(const ForRange& stmt);
	void EmitReturn(const ReturnStatement& stmt);
        void EmitTry(const TryStatement& stmt);
        void EmitThrow(const ThrowStatement& stmt);

	llvm::Value* Expr(const Expression& expr);
	llvm::Value* EmitConstant(const NativeConstant& constant, int line, int column);
	llvm::Value* EmitUnary(const UnaryExpr& unary);
	llvm::Value* EmitBinary(const BinaryExpr& binary);
	llvm::Value* EmitLogic(const BinaryExpr& binary);
	llvm::Value* EmitCall(const CallExpr& call);
	llvm::Value* EmitIndirectCall(const CallExpr& call);
	llvm::Value* EmitCast(const CastExpr& cast);
	llvm::Value* EmitInterpolated(const InterpolatedExpr& interp);
	llvm::Value* EmitTernary(const TernaryExpr& ternary);
	llvm::Value* EmitNullCoalesce(const NullCoalesceExpr& nc);
	llvm::Value* EmitNullAwareMember(const NullAwareMemberExpr& nam);
	llvm::Value* EmitStructLiteral(const StructLiteralExpr& sl);
	llvm::Value* EmitText(const Expression& expr, const FunctionSymbol* converter);
	llvm::Value* EmitStringOp(const std::string& op, llvm::Value* left, llvm::Value* right);
	llvm::Value* EmitArray(const ArrayExpr& array);
	llvm::Value* EmitIndex(const IndexExpr& index);
	llvm::Value* EmitMember(const MemberExpr& member);
	llvm::Value* EmitConstruct(const CallExpr& call);
	llvm::Value* CallUser(
		const FunctionSymbol& function,
		const std::vector<llvm::Value*>& arguments,
		int line,
		int column
	);
	bool IsPlace(const Expression& expr) const;
	llvm::Value* Place(const Expression& target);
	llvm::Value* Slot(const IdentExpr& ident);
	void FillDefaults(llvm::Value* array, llvm::Value* start, const Type* element, int line, int column);
	void Rebind(const Expression& ref, const Expression& target);
	llvm::StructType* RefType();
	bool MayMove(const Expression& target) const;
	llvm::Value* BindRef(const Expression& target);
	llvm::Value* ResolveRef(llvm::Value* ref, int line);
	llvm::Value* ObjectPlace(const Expression& object);
	llvm::Value* ElementPlace(const IndexExpr& index);
	llvm::Value* FieldPlace(const MemberExpr& member);
	llvm::Value* FieldPlaceForNullAware(const NullAwareMemberExpr& member, llvm::Value* objectVal);

	llvm::Value* Arith(
		const std::string& op,
		const Type* type,
		llvm::Value* left,
		llvm::Value* right,
		int line
	);
	llvm::Value* Compare(
		const std::string& op,
		const Type* type,
		llvm::Value* left,
		llvm::Value* right
	);
	llvm::Value* Checked(
		llvm::Intrinsic::ID id,
		llvm::Value* left,
		llvm::Value* right,
		int line
	);
	llvm::Value* DivMod(
		bool isDivide,
		llvm::Value* left,
		llvm::Value* right,
		int line
	);
	void GuardPanic(llvm::Value* condition, const std::string& message, int line);
        llvm::CallInst* SetjmpCall(llvm::Value* buffer);
        void EmitExitUnwind(std::size_t base);

private:
	TypeTable& mTypes;
	DiagnosticList& mDiags;
	std::string mFile;
	bool mDebug;
	bool mValidate;
	bool mSplit = false;
	std::string mOwnerFile;
	bool mIsEntry = false;
	std::vector<std::string> mInitNames;
	std::string mOwnInitName;
	llvm::LLVMContext mContext;
	std::unique_ptr<llvm::Module> mModule;
	llvm::IRBuilder<> mBuilder;
	llvm::DIBuilder* mDbg = nullptr;
	llvm::DIFile* mDbgFile = nullptr;
	llvm::DICompileUnit* mDbgCu = nullptr;
	llvm::Function* mCurrent = nullptr;
	llvm::Function* mGlobalInit = nullptr;
	std::map<int, llvm::Value*> mLocals;
	std::map<int, llvm::Value*> mGlobals;
	std::set<int> mRefs;
	std::set<int> mElementRefs; // 'ref' variables whose slot holds a BlRef
	std::vector<std::pair<const Type*, llvm::Value*>> mPendingTouched;
	std::map<std::string, llvm::Constant*> mStrings;
	std::map<const Type*, llvm::StructType*> mStructs;
	std::map<const Type*, std::vector<unsigned>> mStructFieldIndexMap;
	std::vector<LoopTargets> mLoops;
        std::vector<std::size_t> mLoopTryBase;
	std::map<const Type*, llvm::Function*> mCopies;
	std::map<const Type*, const FunctionSymbol*> mInvariants;
	std::set<const Expression*> mWatched;
	std::vector<std::pair<const Type*, llvm::Value*>> mTouched;
	const FunctionStatement* mChecked = nullptr;
        struct ThrowFrame {
                llvm::BasicBlock* catchDispatch;
                const Statement* finallyBody = nullptr;
        };
        std::vector<ThrowFrame> mThrows;
};

struct SplitModule {
	std::string file;
	std::unique_ptr<class CodeGen> generator;
	std::unique_ptr<llvm::Module> module;
};

std::vector<std::string> ProgramModuleFiles(
	const std::vector<StatementPointer>& program,
	const std::string& entryFile);

bool GenerateModules(
	TypeTable& types,
	DiagnosticList& diags,
	std::vector<StatementPointer>& program,
	const std::string& entryFile,
	bool debug,
	unsigned jobs,
	const std::set<std::string>& skip,
	std::vector<SplitModule>& out,
	std::string& error);

#endif // !CODEGEN_H