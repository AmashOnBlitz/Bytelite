#include "CodeGen.h"
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <set>
#include <thread>
#include <llvm/BinaryFormat/Dwarf.h>
#include <llvm/IR/Verifier.h>
#include <llvm/IR/DIBuilder.h>
#include <llvm/Support/raw_ostream.h>

CodeGen::CodeGen(TypeTable& types, DiagnosticList& diags, const std::string& file, bool debug, bool validate)
	: mTypes(types),
	mDiags(diags),
	mFile(file),
	mDebug(debug),
	mValidate(validate),
	mModule(std::make_unique<llvm::Module>("bytevite", mContext)),
	mBuilder(mContext)
{
	if (mDebug) {
		mDbg = new llvm::DIBuilder(*mModule);
		mDbgFile = mDbg->createFile(file, ".");
		mDbgCu = mDbg->createCompileUnit(
			llvm::dwarf::DW_LANG_C,
			mDbgFile,
			"bytevite",
			false,
			"",
			0);
		mModule->addModuleFlag(llvm::Module::Warning, "Debug Info Version", 3);
#ifdef _WIN32
		mModule->addModuleFlag(llvm::Module::Warning, "CodeView", 1);
#endif
	}
}

std::unique_ptr<llvm::Module> CodeGen::TakeModule()
{
	return std::move(mModule);
}

bool CodeGen::Generate(std::vector<StatementPointer>& program)
{
	return GenerateImpl(program);
}

bool CodeGen::GenerateForModule(std::vector<StatementPointer>& program)
{
	return GenerateImpl(program);
}

bool CodeGen::GenerateImpl(std::vector<StatementPointer>& program)
{
	try {
		DeclareProgram(program);
		EmitGlobals(program);

		for (auto& statement : program) {
			auto* function = dynamic_cast<FunctionStatement*>(statement.get());
			if (function && !function->isNative && function->body && function->typeParams.empty()
				&& (mValidate || !function->isValidation)
				&& Owns(*statement))
				EmitFunction(*function);

			auto* typeDecl = dynamic_cast<TypeDeclStatement*>(statement.get());
			if (typeDecl) {
				const bool ownedType = Owns(*statement);
				for (auto& method : typeDecl->methods) {
					auto* fn = dynamic_cast<FunctionStatement*>(method.get());
					if (fn && !fn->isNative && fn->body && ownedType)
						EmitFunction(*fn);
				}
			}
		}

		if (!mSplit || mIsEntry)
			EmitEntry(program);
	}
	catch (const CodegenError&) {
		return false;
	}

	if (mDbg)
		mDbg->finalize();

	if (llvm::verifyModule(*mModule, &llvm::errs())) {
		mDiags.Add(Stage::Codegen, mFile, 1, 1, "internal error: the generated IR is invalid");
		return false;
	}
	return true;
}

void CodeGen::Unsupported(int line, int column, const std::string& what)
{
	mDiags.Add(Stage::Codegen, mFile, line, column,
			   what + " is not supported by the native backend yet");
	throw CodegenError{};
}

llvm::Type* CodeGen::LowerType(const Type* type, int line, int column)
{
	if (type == mTypes.Void())
		return mBuilder.getVoidTy();
	if (type == mTypes.Int())
		return mBuilder.getInt64Ty();
	if (type == mTypes.Float())
		return mBuilder.getDoubleTy();
	if (type == mTypes.Bool())
		return mBuilder.getInt1Ty();
	if (type == mTypes.String())
		return mBuilder.getPtrTy();
	if (type == mTypes.Null())
		return mBuilder.getInt8Ty();
        if (type->kind == TypeKind::Enum)
                return mBuilder.getInt64Ty();
	if (type->kind == TypeKind::Nullable) {
		const Type* underlying = type->GetUnderlying();
		llvm::Type* valueType = LowerType(underlying, line, column);
		return llvm::StructType::get(mContext, { mBuilder.getInt1Ty(), valueType });
	}
	if (type->kind == TypeKind::Array) {
		LowerType(type->element, line, column);
		return mBuilder.getPtrTy();
	}
	if (type->kind == TypeKind::Struct)
		return StructFor(type, line, column);
	if (type->kind == TypeKind::Class) {
		StructFor(type, line, column);
		return mBuilder.getPtrTy();
	}
	if (type->kind == TypeKind::Function)
		return mBuilder.getPtrTy();

	Unsupported(line, column, "the type '" + type->name + "'");
}

llvm::Type* CodeGen::BorderType(const Type* type, int line, int column)
{
        if (type->kind == TypeKind::Struct && type->isNative) {
                StructFor(type, line, column);
                return mBuilder.getPtrTy();
        }
        return LowerType(type, line, column);
}

llvm::StructType* CodeGen::StructFor(const Type* type, int line, int column)
{
	auto found = mStructs.find(type);
	if (found != mStructs.end())
		return found->second;
        if (type->isNative && type->kind == TypeKind::Class)
		Unsupported(line, column, "native types");

	llvm::StructType* created = llvm::StructType::create(mContext, type->name);
	mStructs[type] = created;

	std::vector<const FieldInfo*> nonNullableFields;
	std::vector<const FieldInfo*> nullableFields;
	for (const FieldInfo& field : type->fields) {
		if (field.type->kind == TypeKind::Nullable)
			nullableFields.push_back(&field);
		else
			nonNullableFields.push_back(&field);
	}

	std::vector<unsigned> fieldIndexMap(type->fields.size());
	unsigned idx = 0;
	for (const FieldInfo* field : nonNullableFields) {
		for (std::size_t i = 0; i < type->fields.size(); i++) {
			if (&type->fields[i] == field) {
				fieldIndexMap[i] = idx++;
				break;
			}
		}
	}
	for (const FieldInfo* field : nullableFields) {
		for (std::size_t i = 0; i < type->fields.size(); i++) {
			if (&type->fields[i] == field) {
				fieldIndexMap[i] = idx++;
				break;
			}
		}
	}
	mStructFieldIndexMap[type] = fieldIndexMap;

	std::vector<llvm::Type*> fields;
	for (const FieldInfo* field : nonNullableFields)
		fields.push_back(LowerType(field->type, line, column));
	for (const FieldInfo* field : nullableFields)
		fields.push_back(LowerType(field->type, line, column));
	created->setBody(fields);
	return created;
}

llvm::StructType* CodeGen::ArrayHeader()
{
	if (llvm::StructType* found = llvm::StructType::getTypeByName(mContext, "BlArray"))
		return found;
	return llvm::StructType::create(
		mContext,
		{ mBuilder.getInt64Ty(), mBuilder.getInt64Ty(), mBuilder.getPtrTy() },
		"BlArray");
}

llvm::Value* CodeGen::SizeOf(llvm::Type* type)
{
	llvm::Value* end = mBuilder.CreateGEP(
		type,
		llvm::ConstantPointerNull::get(mBuilder.getPtrTy()),
		{ mBuilder.getInt64(1) }
	);
	return mBuilder.CreatePtrToInt(end, mBuilder.getInt64Ty());
}

llvm::Value* CodeGen::NewArray(llvm::Type* element, llvm::Value* count)
{
	llvm::Type* ptr = mBuilder.getPtrTy();
	llvm::Type* integer = mBuilder.getInt64Ty();
	return mBuilder.CreateCall(
		RuntimeFunction("bl_array_new", ptr, { integer, integer }),
		{ count, SizeOf(element) }
	);
}

llvm::Value* CodeGen::ArrayLength(llvm::Value* array)
{
	return mBuilder.CreateLoad(
		mBuilder.getInt64Ty(),
		mBuilder.CreateStructGEP(ArrayHeader(), array, 0)
	);
}

llvm::Value* CodeGen::ArrayDataPtr(llvm::Value* array)
{
	return mBuilder.CreateLoad(
		mBuilder.getPtrTy(),
		mBuilder.CreateStructGEP(ArrayHeader(), array, 2)
	);
}

void CodeGen::FillDefaults(llvm::Value* array, llvm::Value* start, const Type* element, int line, int column)
{
	llvm::Type* integer = mBuilder.getInt64Ty();
	llvm::Type* elementTy = LowerType(element, line, column);
	llvm::AllocaInst* index = EntryAlloca(integer, "fill.i");
	mBuilder.CreateStore(start, index);

	llvm::BasicBlock* checkBlock = Block("fill.check");
	llvm::BasicBlock* bodyBlock = Block("fill.body");
	llvm::BasicBlock* endBlock = Block("fill.end");
	mBuilder.CreateBr(checkBlock);

	mBuilder.SetInsertPoint(checkBlock);
	llvm::Value* i = mBuilder.CreateLoad(integer, index);
	mBuilder.CreateCondBr(mBuilder.CreateICmpSLT(i, ArrayLength(array)), bodyBlock, endBlock);

	mBuilder.SetInsertPoint(bodyBlock);
	llvm::Value* value = ZeroValue(element, line, column);
	llvm::Value* current = mBuilder.CreateLoad(integer, index);
	mBuilder.CreateStore(value, mBuilder.CreateGEP(elementTy, ArrayDataPtr(array), { current }));
	mBuilder.CreateStore(mBuilder.CreateAdd(current, mBuilder.getInt64(1)), index);
	mBuilder.CreateBr(checkBlock);

	mBuilder.SetInsertPoint(endBlock);
}

llvm::Value* CodeGen::ArrayElementSize(const Type* element, int line, int column)
{
	return SizeOf(LowerType(element, line, column));
}

llvm::Value* CodeGen::ArrayMethod(
	const std::string& name,
	llvm::Value* array,
	const std::vector<llvm::Value*>& args,
	const Type* elementType,
	int line,
	int column)
{
	llvm::Type* ptr = mBuilder.getPtrTy();
	llvm::Type* integer = mBuilder.getInt64Ty();
	llvm::Value* elemSize = ArrayElementSize(elementType, line, column);
	StoreLine(line);

	if (name == "length")
		return ArrayLength(array);

	auto spill = [&](llvm::Value* value) -> llvm::Value* {
		llvm::Type* ty = value->getType();
		llvm::AllocaInst* slot = EntryAlloca(ty, "arr.arg");
		mBuilder.CreateStore(value, slot);
		return slot;
	};

	if (name == "push") {
		mBuilder.CreateCall(
			RuntimeFunction("bl_array_push", mBuilder.getVoidTy(), { ptr, ptr, integer }),
			{ array, spill(args[0]), elemSize });
		return array;
	}
	if (name == "pop") {
		llvm::Type* elemTy = LowerType(elementType, line, column);
		llvm::AllocaInst* slot = EntryAlloca(elemTy, "pop");
		mBuilder.CreateCall(
			RuntimeFunction("bl_array_pop", mBuilder.getVoidTy(), { ptr, ptr, integer }),
			{ array, slot, elemSize });
		return mBuilder.CreateLoad(elemTy, slot);
	}
	if (name == "insert") {
		mBuilder.CreateCall(
			RuntimeFunction("bl_array_insert", mBuilder.getVoidTy(), { ptr, integer, ptr, integer }),
			{ array, args[0], spill(args[1]), elemSize });
		return array;
	}
	if (name == "remove") {
		mBuilder.CreateCall(
			RuntimeFunction("bl_array_remove", mBuilder.getVoidTy(), { ptr, integer, integer }),
			{ array, args[0], elemSize });
		return array;
	}
	if (name == "resize") {
		llvm::Value* before = ArrayLength(array);
		if (elementType->kind == TypeKind::Class || elementType->kind == TypeKind::Function)
			GuardPanic(mBuilder.CreateICmpSGT(args[0], before),
				"resize can't create new " + elementType->name + " values; use push", line);
		StoreLine(line);
		mBuilder.CreateCall(
			RuntimeFunction("bl_array_resize", mBuilder.getVoidTy(), { ptr, integer, integer }),
			{ array, args[0], elemSize });
		if (elementType->kind == TypeKind::Array || elementType->kind == TypeKind::Struct
			|| elementType->kind == TypeKind::Nullable || elementType == mTypes.String())
			FillDefaults(array, before, elementType, line, column);
		return array;
	}
	if (name == "concat") {
		return mBuilder.CreateCall(
			RuntimeFunction("bl_array_concat", ptr, { ptr, ptr, integer }),
			{ array, args[0], elemSize });
	}
	if (name == "clone")
		return RuntimeCall("bl_array_slice", ptr, { array, mBuilder.getInt64(0), ArrayLength(array), elemSize });
	if (name == "slice") {
		llvm::Value* end = args.size() == 2 ? args[1] : ArrayLength(array);
		return RuntimeCall("bl_array_slice", ptr, { array, args[0], end, elemSize });
	}
	if (name == "reverse") {
		RuntimeCall("bl_array_reverse", mBuilder.getVoidTy(), { array, elemSize });
		return array;
	}
	if (name == "sort") {
		std::string sorter = "bl_array_sort_str";
		if (elementType == mTypes.Int())
			sorter = "bl_array_sort_int";
		else if (elementType == mTypes.Float())
			sorter = "bl_array_sort_float";

		RuntimeCall(sorter, mBuilder.getVoidTy(), { array });
		return array;
	}
	if (name == "clear") {
		mBuilder.CreateStore(mBuilder.getInt64(0), mBuilder.CreateStructGEP(ArrayHeader(), array, 0));
		return array;
	}
	if (name == "isEmpty") {
		return mBuilder.CreateICmpEQ(ArrayLength(array), mBuilder.getInt64(0));
	}
	if (name == "join")
		return RuntimeCall("bl_str_join", ptr, { array, args[0] });
	Unsupported(line, column, "array method '" + name + "'");
}

llvm::Value* CodeGen::RuntimeCall(
	const std::string& name,
	llvm::Type* result,
	const std::vector<llvm::Value*>& args)
{
	std::vector<llvm::Type*> params;
	for (llvm::Value* arg : args)
		params.push_back(arg->getType());

	return mBuilder.CreateCall(RuntimeFunction(name, result, params), args);
}

llvm::Value* CodeGen::StringMethod(const CallExpr& call)
{
	auto* member = dynamic_cast<const MemberExpr*>(call.callee.get());
	llvm::Value* text = Expr(*member->object);

	std::vector<llvm::Value*> args = { text };
	for (const auto& argument : call.args)
		args.push_back(Expr(*argument));

	llvm::Type* ptr = mBuilder.getPtrTy();
	llvm::Type* integer = mBuilder.getInt64Ty();
	llvm::Type* flag = mBuilder.getInt1Ty();
	const std::string& name = call.stringMethod;

	StoreLine(call.line);
	SetLoc(call.line, call.column);

	if (name == "length")
		return ArrayLength(text);
	if (name == "substring") {
		if (args.size() == 2)
			args.push_back(ArrayLength(text));
		return RuntimeCall("bl_str_sub", ptr, args);
	}
	if (name == "indexOf")
		return RuntimeCall("bl_str_index_of", integer, args);
	if (name == "contains") {
		llvm::Value* at = RuntimeCall("bl_str_index_of", integer, args);
		return mBuilder.CreateICmpSGE(at, mBuilder.getInt64(0));
	}
	if (name == "startsWith")
		return RuntimeCall("bl_str_starts_with", flag, args);
	if (name == "endsWith")
		return RuntimeCall("bl_str_ends_with", flag, args);
	if (name == "trim")
		return RuntimeCall("bl_str_trim", ptr, args);
	if (name == "toUpper")
		return RuntimeCall("bl_str_upper", ptr, args);
	if (name == "toLower")
		return RuntimeCall("bl_str_lower", ptr, args);
	if (name == "split")
		return RuntimeCall("bl_str_split", ptr, args);
	if (name == "replace")
		return RuntimeCall("bl_str_replace", ptr, args);

	Unsupported(call.line, call.column, "String method '" + name + "'");
}

llvm::Value* CodeGen::EmitBuiltin(const CallExpr& call)
{
	llvm::Value* value = Expr(*call.args[0]);
	StoreLine(call.line);
	SetLoc(call.line, call.column);

	if (call.builtin == "copy")
		return CopyValue(value, call.args[0]->type, call.line, call.column);

	const bool isInt = call.builtin == "tryParseInt";
	llvm::Type* numberType = isInt ? mBuilder.getInt64Ty() : mBuilder.getDoubleTy();

	llvm::AllocaInst* slot = EntryAlloca(numberType, "parse");
	mBuilder.CreateStore(llvm::Constant::getNullValue(numberType), slot);

	llvm::Value* ok = RuntimeCall(
		isInt ? "bl_try_parse_int" : "bl_try_parse_float",
		mBuilder.getInt1Ty(),
		{ value, slot }
	);

	llvm::Value* result = llvm::PoisonValue::get(LowerType(call.type, call.line, call.column));
	result = mBuilder.CreateInsertValue(result, mBuilder.CreateNot(ok), 0);
	return mBuilder.CreateInsertValue(result, mBuilder.CreateLoad(numberType, slot), 1);
}

llvm::Value* CodeGen::ValuesEqual(
	llvm::Value* left,
	llvm::Value* right,
	const Type* type,
	const FunctionSymbol* equals,
	int line,
	int column)
{
	if (equals)
		return CallUser(*equals, { left, right }, line, column);

	if (type->kind == TypeKind::Nullable) {
		llvm::Value* leftNull = mBuilder.CreateExtractValue(left, 0);
		llvm::Value* rightNull = mBuilder.CreateExtractValue(right, 0);
		llvm::Value* same = ValuesEqual(
			mBuilder.CreateExtractValue(left, 1),
			mBuilder.CreateExtractValue(right, 1),
			type->GetUnderlying(),
			nullptr,
			line,
			column
		);
		llvm::Value* bothNull = mBuilder.CreateAnd(leftNull, rightNull);
		llvm::Value* neitherNull = mBuilder.CreateAnd(mBuilder.CreateNot(leftNull), mBuilder.CreateNot(rightNull));
		return mBuilder.CreateOr(bothNull, mBuilder.CreateAnd(neitherNull, same));
	}

	if (type == mTypes.String())
		return EmitStringOp("==", left, right);
	return Compare("==", type, left, right);
}

llvm::Value* CodeGen::SearchArray(const CallExpr& call)
{
	auto* member = dynamic_cast<const MemberExpr*>(call.callee.get());
	const Type* elementType = member->object->type->element;

	llvm::Value* array = Expr(*member->object);
	llvm::Value* wanted = Expr(*call.args[0]);
	llvm::Type* elementTy = LowerType(elementType, call.line, call.column);
	llvm::Type* integer = mBuilder.getInt64Ty();
	ArrayHeader();
	SetLoc(call.line, call.column);

	llvm::AllocaInst* index = EntryAlloca(integer, "find.i");
	llvm::AllocaInst* found = EntryAlloca(integer, "find.at");
	mBuilder.CreateStore(mBuilder.getInt64(0), index);
	mBuilder.CreateStore(llvm::ConstantInt::getSigned(mBuilder.getInt64Ty(), -1), found);

	llvm::BasicBlock* checkBlock = Block("find.check");
	llvm::BasicBlock* bodyBlock = Block("find.body");
	llvm::BasicBlock* hitBlock = Block("find.hit");
	llvm::BasicBlock* nextBlock = Block("find.next");
	llvm::BasicBlock* endBlock = Block("find.end");
	mBuilder.CreateBr(checkBlock);

	mBuilder.SetInsertPoint(checkBlock);
	llvm::Value* i = mBuilder.CreateLoad(integer, index);
	mBuilder.CreateCondBr(mBuilder.CreateICmpSLT(i, ArrayLength(array)), bodyBlock, endBlock);

	mBuilder.SetInsertPoint(bodyBlock);
	llvm::Value* element = mBuilder.CreateLoad(
		elementTy,
		mBuilder.CreateGEP(elementTy, ArrayDataPtr(array), { i })
	);
	llvm::Value* same = ValuesEqual(element, wanted, elementType, call.elementEquals, call.line, call.column);
	mBuilder.CreateCondBr(same, hitBlock, nextBlock);

	mBuilder.SetInsertPoint(hitBlock);
	mBuilder.CreateStore(i, found);
	mBuilder.CreateBr(endBlock);

	mBuilder.SetInsertPoint(nextBlock);
	mBuilder.CreateStore(mBuilder.CreateAdd(i, mBuilder.getInt64(1)), index);
	mBuilder.CreateBr(checkBlock);

	mBuilder.SetInsertPoint(endBlock);
	return mBuilder.CreateLoad(integer, found);
}

bool CodeGen::NeedsCopy(const Type* type) const
{
	if (type->kind == TypeKind::Array)
		return true;
	if (type->kind == TypeKind::Nullable)
		return NeedsCopy(type->GetUnderlying());
	if (type->kind == TypeKind::Struct) {
		for (const FieldInfo& field : type->fields) {
			if (NeedsCopy(field.type))
				return true;
		}
	}
	return false;
}

llvm::Value* CodeGen::CopyValue(llvm::Value* value, const Type* type, int line, int column)
{
	if (!NeedsCopy(type))
		return value;

	if (type->kind == TypeKind::Array)
		return mBuilder.CreateCall(CopyFunction(type, line, column), { value });

	if (type->kind == TypeKind::Struct) {
		StructFor(type, line, column);
		const std::vector<unsigned> fieldMap = mStructFieldIndexMap[type];

		for (std::size_t i = 0; i < type->fields.size(); i++) {
			const Type* fieldType = type->fields[i].type;
			if (!NeedsCopy(fieldType)) continue;

			llvm::Value* piece = mBuilder.CreateExtractValue(value, fieldMap[i]);
			value = mBuilder.CreateInsertValue(value, CopyValue(piece, fieldType, line, column), fieldMap[i]);
		}
		return value;
	}

	llvm::Value* isNull = mBuilder.CreateExtractValue(value, 0);
	llvm::BasicBlock* startBlock = mBuilder.GetInsertBlock();
	llvm::BasicBlock* valueBlock = Block("copy.value");
	llvm::BasicBlock* mergeBlock = Block("copy.merge");
	mBuilder.CreateCondBr(isNull, mergeBlock, valueBlock);

	mBuilder.SetInsertPoint(valueBlock);
	llvm::Value* inner = mBuilder.CreateExtractValue(value, 1);
	llvm::Value* copied = mBuilder.CreateInsertValue(
		value,
		CopyValue(inner, type->GetUnderlying(), line, column),
		1
	);
	llvm::BasicBlock* valueEnd = mBuilder.GetInsertBlock();
	mBuilder.CreateBr(mergeBlock);

	mBuilder.SetInsertPoint(mergeBlock);
	llvm::PHINode* phi = mBuilder.CreatePHI(value->getType(), 2);
	phi->addIncoming(value, startBlock);
	phi->addIncoming(copied, valueEnd);
	return phi;
}

llvm::Function* CodeGen::CopyFunction(const Type* type, int line, int column)
{
	auto existing = mCopies.find(type);
	if (existing != mCopies.end())
		return existing->second;

	llvm::Type* ptr = mBuilder.getPtrTy();
	llvm::Type* integer = mBuilder.getInt64Ty();
	const Type* elementType = type->element;
	llvm::Type* elementTy = LowerType(elementType, line, column);
	ArrayHeader();

	auto* signature = llvm::FunctionType::get(ptr, { ptr }, false);
	auto* function = llvm::Function::Create(
		signature,
		llvm::Function::InternalLinkage,
		"bl_copy",
		mModule.get()
	);
	mCopies[type] = function;

	llvm::IRBuilder<>::InsertPointGuard guard(mBuilder);
	llvm::Function* caller = mCurrent;
	mCurrent = function;
	mBuilder.SetCurrentDebugLocation(llvm::DebugLoc());

	llvm::BasicBlock* entry = Block("entry");
	llvm::BasicBlock* nullBlock = Block("copy.null");
	llvm::BasicBlock* fullBlock = Block("copy.full");
	mBuilder.SetInsertPoint(entry);

	llvm::Value* source = function->getArg(0);
	mBuilder.CreateCondBr(
		mBuilder.CreateICmpEQ(source, llvm::ConstantPointerNull::get(mBuilder.getPtrTy())),
		nullBlock,
		fullBlock
	);

	mBuilder.SetInsertPoint(nullBlock);
	mBuilder.CreateRet(source);

	mBuilder.SetInsertPoint(fullBlock);
	llvm::Value* length = ArrayLength(source);
	llvm::Value* result = RuntimeCall(
		"bl_array_slice",
		ptr,
		{ source, mBuilder.getInt64(0), length, SizeOf(elementTy) }
	);

	if (NeedsCopy(elementType)) {
		llvm::AllocaInst* index = EntryAlloca(integer, "copy.i");
		mBuilder.CreateStore(mBuilder.getInt64(0), index);

		llvm::BasicBlock* checkBlock = Block("copy.check");
		llvm::BasicBlock* bodyBlock = Block("copy.body");
		llvm::BasicBlock* endBlock = Block("copy.end");
		mBuilder.CreateBr(checkBlock);

		mBuilder.SetInsertPoint(checkBlock);
		llvm::Value* i = mBuilder.CreateLoad(integer, index);
		mBuilder.CreateCondBr(mBuilder.CreateICmpSLT(i, length), bodyBlock, endBlock);

		mBuilder.SetInsertPoint(bodyBlock);
		llvm::Value* place = mBuilder.CreateGEP(elementTy, ArrayDataPtr(result), { i });
		llvm::Value* element = mBuilder.CreateLoad(elementTy, place);
		mBuilder.CreateStore(CopyValue(element, elementType, line, column), place);
		mBuilder.CreateStore(mBuilder.CreateAdd(i, mBuilder.getInt64(1)), index);
		mBuilder.CreateBr(checkBlock);

		mBuilder.SetInsertPoint(endBlock);
	}
	mBuilder.CreateRet(result);

	mCurrent = caller;
	return function;
}

llvm::Function* CodeGen::FunctionFor(const FunctionSymbol& symbol, int line, int column)
{
	if (llvm::Function* existing = mModule->getFunction(symbol.mangled))
		return existing;

        const bool isNative = symbol.native != nullptr;
	std::vector<llvm::Type*> params;
	for (std::size_t i = 0; i < symbol.params.size(); i++) {
		if (i < symbol.paramRefs.size() && symbol.paramRefs[i]) {
			params.push_back(mBuilder.getPtrTy());
			continue;
		}
		const Type* param = symbol.params[i];
		params.push_back(isNative ? BorderType(param, line, column) : LowerType(param, line, column));
	}
        llvm::Type* result = isNative
                ? BorderType(symbol.returnType, line, column)
                : LowerType(symbol.returnType, line, column);

	auto* type = llvm::FunctionType::get(result, params, false);
	const llvm::Function::LinkageTypes linkage = isNative
		? llvm::Function::ExternalLinkage
		: (mSplit ? llvm::Function::ExternalLinkage : llvm::Function::InternalLinkage);
	auto* function = llvm::Function::Create(
		type,
		linkage,
		symbol.mangled,
		mModule.get()
	);

	if (isNative) {
		for (unsigned i = 0; i < params.size(); i++) {
			if (params[i]->isIntegerTy(1))
				function->addParamAttr(i, llvm::Attribute::ZExt);
		}
		if (result->isIntegerTy(1))
			function->addRetAttr(llvm::Attribute::ZExt);
	}
	return function;
}

llvm::FunctionType* CodeGen::FunctionTypeFor(const Type* type, int line, int column)
{
	std::vector<llvm::Type*> params;
	for (const Type* param : type->params)
		params.push_back(LowerType(param, line, column));
	return llvm::FunctionType::get(LowerType(type->returnType, line, column), params, false);
}

llvm::FunctionCallee CodeGen::RuntimeFunction(
	const std::string& name,
	llvm::Type* result,
	const std::vector<llvm::Type*>& params)
{
	auto* type = llvm::FunctionType::get(result, params, false);
	llvm::FunctionCallee callee = mModule->getOrInsertFunction(name, type);
	if (auto* function = llvm::dyn_cast<llvm::Function>(callee.getCallee())) {
		for (unsigned i = 0; i < params.size(); i++) {
			if (params[i]->isIntegerTy(1))
				function->addParamAttr(i, llvm::Attribute::ZExt);
		}
		if (result->isIntegerTy(1))
			function->addRetAttr(llvm::Attribute::ZExt);
	}
	return callee;
}

llvm::Constant* CodeGen::StringConstant(const std::string& text)
{
	auto found = mStrings.find(text);
	if (found != mStrings.end())
		return found->second;

	llvm::Type* chars = llvm::ArrayType::get(mBuilder.getInt8Ty(), text.size() + 1);
	llvm::StructType* type = llvm::StructType::get(mContext, { mBuilder.getInt64Ty(), chars });
	llvm::Constant* body = llvm::ConstantStruct::get(type, {
		mBuilder.getInt64(text.size()),
		llvm::ConstantDataArray::getString(mContext, llvm::StringRef(text.data(), text.size()), true)
													 });

	auto* global = new llvm::GlobalVariable(
		*mModule,
		type,
		true,
		llvm::GlobalValue::PrivateLinkage,
		body,
		".str"
	);
	global->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);
	mStrings[text] = global;
	return global;
}

llvm::Value* CodeGen::ZeroValue(const Type* type, int line, int column)
{
	if (type == mTypes.String())
		return StringConstant("");
	if (type == mTypes.Null())
		return mBuilder.getInt8(0);
	if (type->kind == TypeKind::Nullable) {
		const Type* underlying = type->GetUnderlying();
		llvm::Type* nullableType = LowerType(type, line, column);
		llvm::Value* result = llvm::PoisonValue::get(nullableType);
		result = mBuilder.CreateInsertValue(result, mBuilder.getInt1(true), 0);
		result = mBuilder.CreateInsertValue(result, ZeroValue(underlying, line, column), 1);
		return result;
	}
	if (type->kind == TypeKind::Array)
		return NewArray(LowerType(type->element, line, column), mBuilder.getInt64(0));
	if (type->kind == TypeKind::Struct) {
		llvm::StructType* structType = StructFor(type, line, column);
		llvm::Value* result = llvm::PoisonValue::get(structType);

		auto mapIt = mStructFieldIndexMap.find(type);
		for (std::size_t i = 0; i < type->fields.size(); i++) {
			unsigned llvmIndex = static_cast<unsigned>(i);
			if (mapIt != mStructFieldIndexMap.end() && i < mapIt->second.size())
				llvmIndex = mapIt->second[i];
			result = mBuilder.CreateInsertValue(result, ZeroValue(type->fields[i].type, line, column), llvmIndex);
		}
		return result;
	}
	return llvm::Constant::getNullValue(LowerType(type, line, column));
}

llvm::Value* CodeGen::WrapNullable(const Type* nullableType, llvm::Value* value, int line, int column) {
	llvm::Value* result = llvm::PoisonValue::get(LowerType(nullableType, line, column));
	result = mBuilder.CreateInsertValue(result, mBuilder.getInt1(false), 0);
	return mBuilder.CreateInsertValue(result, value, 1);
}

void CodeGen::StoreLine(int line)
{
	if (mSplit && !mModule->getNamedGlobal("bl_line")) {
		new llvm::GlobalVariable(
			*mModule,
			mBuilder.getInt32Ty(),
			false,
			llvm::GlobalValue::ExternalLinkage,
			nullptr,
			"bl_line");
	}
	llvm::Constant* slot = mModule->getOrInsertGlobal("bl_line", mBuilder.getInt32Ty());
	mBuilder.CreateStore(mBuilder.getInt32(line), slot);
}

void CodeGen::SetLoc(int line, int column)
{
	if (!mDbg || !mCurrent)
		return;
	llvm::DISubprogram* sub = mCurrent->getSubprogram();
	if (!sub)
		return;
	int currentDepth = 0;
	(void)currentDepth;
	mBuilder.SetCurrentDebugLocation(
		llvm::DILocation::get(mContext, line ? line : 1, column ? column : 1, sub));
}

llvm::FunctionCallee CodeGen::PanicFunction()
{
	auto* type = llvm::FunctionType::get(
		mBuilder.getVoidTy(),
		{ mBuilder.getPtrTy(), mBuilder.getInt32Ty() },
		false
	);
	llvm::FunctionCallee callee = mModule->getOrInsertFunction("bl_panic", type);
	if (auto* function = llvm::dyn_cast<llvm::Function>(callee.getCallee()))
		function->addFnAttr(llvm::Attribute::NoReturn);
	return callee;
}

llvm::BasicBlock* CodeGen::Block(const std::string& name) {
	return llvm::BasicBlock::Create(mContext, name, mCurrent);
}

llvm::AllocaInst* CodeGen::EntryAlloca(llvm::Type* type, const std::string& name)
{
	llvm::BasicBlock& entry = mCurrent->getEntryBlock();
	llvm::IRBuilder<> builder(&entry, entry.begin());
	return builder.CreateAlloca(type, nullptr, name);
}

bool CodeGen::Reachable(const llvm::BasicBlock* target) const
{
	std::set<const llvm::BasicBlock*> seen;
	std::vector<const llvm::BasicBlock*> pending = { &mCurrent->getEntryBlock() };
	while (!pending.empty()) {
		const llvm::BasicBlock* block = pending.back();
		pending.pop_back();
		if (!seen.insert(block).second)
			continue;
		if (block == target)
			return true;

		const llvm::Instruction* end = block->getTerminator();
		if (!end)
			continue;
		for (unsigned i = 0; i < end->getNumSuccessors(); i++)
			pending.push_back(end->getSuccessor(i));
	}
	return false;
}

bool CodeGen::Terminated() const {
	const llvm::BasicBlock* block = mBuilder.GetInsertBlock();
	return !block->empty() && block->back().isTerminator();
}

void CodeGen::DeclareProgram(std::vector<StatementPointer>& program)
{
	for (auto& statement : program) {
		if (auto* decl = dynamic_cast<TypeDeclStatement*>(statement.get())) {
			LowerType(mTypes.Find(decl->name), decl->line, decl->column);
			for (auto& method : decl->methods) {
				auto* fn = dynamic_cast<FunctionStatement*>(method.get());
				if (fn && !fn->isNative && fn->body)
					FunctionFor(*fn->symbol, fn->line, fn->column);
				if (fn && fn->name == "invariant")
					mInvariants[mTypes.Find(decl->name)] = fn->symbol;
			}
			continue;
		}

		auto* function = dynamic_cast<FunctionStatement*>(statement.get());
		if (function && !function->isNative && function->body && function->typeParams.empty()
			&& (mValidate || !function->isValidation))
			FunctionFor(*function->symbol, function->line, function->column);
	}
}

void CodeGen::EmitGlobals(std::vector<StatementPointer>& program)
{
	auto* type = llvm::FunctionType::get(mBuilder.getVoidTy(), false);
	mGlobalInit = llvm::Function::Create(
		type,
		mSplit ? llvm::Function::ExternalLinkage : llvm::Function::InternalLinkage,
		mSplit ? mOwnInitName : "bl_init_globals",
		mModule.get()
	);
	mCurrent = mGlobalInit;
	mBuilder.SetInsertPoint(Block("entry"));

	for (auto& statement : program) {
		auto* decl = dynamic_cast<VarDeclStatement*>(statement.get());
		if (!decl)
			continue;

		const bool owned = !mSplit || statement->file == mOwnerFile;

		if (decl->isRef) {
			if (owned) {
				auto* slot = new llvm::GlobalVariable(
					*mModule,
					RefType(),
					false,
					llvm::GlobalValue::ExternalLinkage,
					llvm::Constant::getNullValue(RefType()),
					decl->name
				);
				mBuilder.CreateStore(mBuilder.CreateLoad(RefType(), BindRef(*decl->init)), slot);
				mGlobals[decl->symbolId] = slot;
				mElementRefs.insert(decl->symbolId);
			}
			else if (!mModule->getNamedGlobal(decl->name)) {
				mGlobals[decl->symbolId] = new llvm::GlobalVariable(
					*mModule,
					RefType(),
					false,
					llvm::GlobalValue::ExternalLinkage,
					nullptr,
					decl->name
				);
			}
			continue;
		}

		llvm::Type* valueType = LowerType(decl->resolvedType, decl->line, decl->column);
		if (!owned) {
			if (!mModule->getNamedGlobal(decl->name)) {
				mGlobals[decl->symbolId] = new llvm::GlobalVariable(
					*mModule,
					valueType,
					false,
					llvm::GlobalValue::ExternalLinkage,
					nullptr,
					decl->name
				);
			}
			continue;
		}

		auto* global = new llvm::GlobalVariable(
			*mModule,
			valueType,
			false,
			mSplit ? llvm::GlobalValue::ExternalLinkage : llvm::GlobalValue::InternalLinkage,
			llvm::Constant::getNullValue(valueType),
			decl->name
		);
		mGlobals[decl->symbolId] = global;
		llvm::Value* start = decl->init
			? Expr(*decl->init)
			: ZeroValue(decl->resolvedType, decl->line, decl->column);
		mBuilder.CreateStore(start, global);
	}

	mBuilder.CreateRetVoid();
}

void CodeGen::EmitFunction(FunctionStatement& function)
{
	llvm::Function* fn = FunctionFor(*function.symbol, function.line, function.column);
	mCurrent = fn;
	mLocals.clear();
	mLoops.clear();

	if (mDbg) {
		llvm::DISubroutineType* subTy = mDbg->createSubroutineType(
			mDbg->getOrCreateTypeArray({}));
		llvm::DISubprogram* sub = mDbg->createFunction(
			mDbgCu,
			function.name,
			function.symbol->mangled,
			mDbgFile,
			function.line,
			subTy,
			0,
			llvm::DINode::FlagPrototyped,
			llvm::DISubprogram::SPFlagDefinition | llvm::DISubprogram::SPFlagOptimized);
		fn->setSubprogram(sub);
	}

	mBuilder.SetInsertPoint(Block("entry"));
	SetLoc(function.line, function.column);

	const bool isMethod = function.symbol && function.symbol->isMethod;
	const bool checksExit = isMethod && function.name != "invariant"
		&& (!function.isPrivate || function.name == "init");
	mChecked = checksExit ? &function : nullptr;
	std::size_t argIndex = 0;
	for (auto it = fn->arg_begin(); it != fn->arg_end(); ++it, ++argIndex) {
		llvm::Argument& argument = *it;
		if (isMethod && argIndex == 0) {
			argument.setName("self");
			llvm::AllocaInst* slot = EntryAlloca(argument.getType(), "self");
			mBuilder.CreateStore(&argument, slot);
			mLocals[function.selfId] = slot;
			continue;
		}
		std::size_t paramIndex = isMethod ? argIndex - 1 : argIndex;
		const Parameter& param = function.params[paramIndex];
		argument.setName(param.name);
		if (param.isRef) {
			llvm::AllocaInst* slot = EntryAlloca(mBuilder.getPtrTy(), param.name);
			mBuilder.CreateStore(&argument, slot);
			mLocals[param.symbolId] = slot;
			mRefs.insert(param.symbolId);
			continue;
		}
		llvm::AllocaInst* slot = EntryAlloca(argument.getType(), param.name);
		mBuilder.CreateStore(&argument, slot);
		mLocals[param.symbolId] = slot;
	}

	EmitStatement(*function.body);

	if (Terminated())
		return;

	llvm::Type* retType = fn->getReturnType();
	if (retType->isVoidTy()) {
		EmitExitCheck();
		mBuilder.CreateRetVoid();
	}
	else {
		if (Reachable(mBuilder.GetInsertBlock()))
			mDiags.AddWarning(Stage::Codegen, mFile, function.line, function.column,
							  "function '" + function.name + "' can reach its end without returning; "
							  "it returns the default " + function.symbol->returnType->name + " value there");
		EmitExitCheck();
		mBuilder.CreateRet(ZeroValue(function.symbol->returnType, function.line, function.column));
	}
}

void CodeGen::EmitEntry(std::vector<StatementPointer>& program)
{
	FunctionStatement* userMain = nullptr;
	for (auto& statement : program) {
		auto* function = dynamic_cast<FunctionStatement*>(statement.get());
		if (function && !function->isNative && function->name == "main")
			userMain = function;
	}
	if (!userMain && !mValidate)
		Unsupported(1, 1, "a program without main");

	auto* type = llvm::FunctionType::get(mBuilder.getInt32Ty(), false);
	mCurrent = llvm::Function::Create(
		type,
		llvm::Function::ExternalLinkage,
		"main",
		mModule.get()
	);
	mBuilder.SetInsertPoint(Block("entry"));
	RuntimeCall("bl_guard_stack", mBuilder.getVoidTy(), {});
	if (mValidate) {
		for (auto& statement : program) {
			auto* function = dynamic_cast<FunctionStatement*>(statement.get());
			if (!function || !function->isValidation)
				continue;
			mBuilder.CreateCall(mGlobalInit);
			RuntimeCall("bl_validate", mBuilder.getVoidTy(), { StringConstant(function->location) });
			mBuilder.CreateCall(FunctionFor(*function->symbol, function->line, function->column));
		}
		mBuilder.CreateRet(mBuilder.getInt32(0));
		return;
	}

	if (mSplit) {
		auto* voidFn = llvm::FunctionType::get(mBuilder.getVoidTy(), false);
		for (const std::string& name : mInitNames) {
			llvm::FunctionCallee callee = mModule->getOrInsertFunction(name, voidFn);
			mBuilder.CreateCall(callee);
		}
	}
	else {
		mBuilder.CreateCall(mGlobalInit);
	}

	llvm::Function* target = FunctionFor(*userMain->symbol, userMain->line, userMain->column);
	llvm::Value* result = mBuilder.CreateCall(target);

	if (target->getReturnType()->isVoidTy())
		mBuilder.CreateRet(mBuilder.getInt32(0));
	else
		mBuilder.CreateRet(mBuilder.CreateTrunc(result, mBuilder.getInt32Ty()));
}

void CodeGen::EmitStatement(const Statement& stmt)
{
	if (Terminated())
		mBuilder.SetInsertPoint(Block("dead"));

	SetLoc(stmt.line, stmt.column);

	if (auto* block = dynamic_cast<const BlockStatement*>(&stmt))
		EmitBlock(*block);
	else if (auto* decl = dynamic_cast<const VarDeclStatement*>(&stmt))
		EmitVarDecl(*decl);
	else if (auto* assign = dynamic_cast<const AssignStatement*>(&stmt))
		EmitCheckedAssign(*assign);
	else if (auto* expression = dynamic_cast<const ExprStatement*>(&stmt))
		Expr(*expression->expr);
	else if (auto* ifStatement = dynamic_cast<const IfStatement*>(&stmt))
		EmitIf(*ifStatement);
	else if (auto* whileStatement = dynamic_cast<const WhileStatement*>(&stmt))
		EmitWhile(*whileStatement);
	else if (auto* forStatement = dynamic_cast<const ForStatement*>(&stmt))
		EmitFor(*forStatement);
	else if (auto* range = dynamic_cast<const ForRange*>(&stmt))
		EmitForRange(*range);
	else if (auto* returnStatement = dynamic_cast<const ReturnStatement*>(&stmt))
		EmitReturn(*returnStatement);
        else if (auto* tryStatement = dynamic_cast<const TryStatement*>(&stmt))
                EmitTry(*tryStatement);
        else if (auto* throwStatement = dynamic_cast<const ThrowStatement*>(&stmt))
                EmitThrow(*throwStatement);
        else if (dynamic_cast<const BreakStatement*>(&stmt)) {
                EmitExitUnwind(mLoopTryBase.empty() ? mThrows.size() : mLoopTryBase.back());
		mBuilder.CreateBr(mLoops.back().breakTo);
        }
        else if (dynamic_cast<const ContinueStatement*>(&stmt)) {
                EmitExitUnwind(mLoopTryBase.empty() ? mThrows.size() : mLoopTryBase.back());
		mBuilder.CreateBr(mLoops.back().continueTo);
        }
	else
		Unsupported(stmt.line, stmt.column, "this statement");
}

void CodeGen::EmitBlock(const BlockStatement& block)
{
	for (const auto& statement : block.statements)
		EmitStatement(*statement);
}

void CodeGen::EmitVarDecl(const VarDeclStatement& decl)
{
	if (decl.isRef) {
		mLocals[decl.symbolId] = BindRef(*decl.init);
		mElementRefs.insert(decl.symbolId);
		return;
	}

	llvm::Type* type = LowerType(decl.resolvedType, decl.line, decl.column);
	llvm::AllocaInst* slot = EntryAlloca(type, decl.name);

	llvm::Value* value = decl.init
		? Expr(*decl.init)
		: ZeroValue(decl.resolvedType, decl.line, decl.column);
	mBuilder.CreateStore(value, slot);
	mLocals[decl.symbolId] = slot;
}

void CodeGen::EmitAssign(const AssignStatement& assign)
{
	if (assign.rebind) {
		Rebind(*assign.target, *assign.value);
		return;
	}
	const bool moves = MayMove(*assign.target);
	mPendingTouched.clear();
	llvm::Value* target = moves ? BindRef(*assign.target) : Place(*assign.target);
	const auto pending = std::move(mPendingTouched);
	mPendingTouched.clear();

	const bool step = assign.op == "++" || assign.op == "--";
	llvm::Value* right = step ? mBuilder.getInt64(1) : Expr(*assign.value);

	llvm::Value* place = moves ? ResolveRef(target, assign.line) : target;
	for (const auto& entry : pending)
		mTouched.push_back({ entry.first, ResolveRef(entry.second, assign.line) });

	const Type* type = assign.target->type;
	if (assign.op == "=") {
		mBuilder.CreateStore(right, place);
		return;
	}

	llvm::Type* llvmType = LowerType(type, assign.line, assign.column);
	llvm::Value* current = mBuilder.CreateLoad(llvmType, place);
	if (assign.userOperator) {
		mBuilder.CreateStore(
			CallUser(*assign.userOperator, { current, right }, assign.line, assign.column),
			place
		);
		return;
	}
	llvm::Value* res = Arith(assign.op.substr(0, 1), type, current, right, assign.line);
	mBuilder.CreateStore(res, place);
}

void CodeGen::EmitCheckedAssign(const AssignStatement& assign)
{
	const Expression* walk = assign.target.get();
	while (walk) {
		if (auto* member = dynamic_cast<const MemberExpr*>(walk)) {
			auto* ident = dynamic_cast<const IdentExpr*>(member->object.get());
			if (!ident || ident->name != "self")
				mWatched.insert(member);
			walk = member->object.get();
		}
		else if (auto* index = dynamic_cast<const IndexExpr*>(walk))
			walk = index->object.get();
		else break;
	}

	EmitAssign(assign);

	for (const auto& [type, place] : mTouched) {
		llvm::Value* value = type->kind == TypeKind::Class
			? place
			: mBuilder.CreateLoad(StructFor(type, assign.line, assign.column), place);
		EmitInvariant(type, value);
	}
	mTouched.clear();
	mWatched.clear();
}

void CodeGen::EmitInvariant(const Type* type, llvm::Value* value)
{
	auto found = mInvariants.find(type);
	if (found == mInvariants.end())
		return;
	const FunctionSymbol& symbol = *found->second;
	mBuilder.CreateCall(FunctionFor(symbol, symbol.line, symbol.column), { value });
}

void CodeGen::EmitExitCheck()
{
	if (!mChecked)
		return;
	llvm::Value* self = mBuilder.CreateLoad(mBuilder.getPtrTy(), mLocals[mChecked->selfId]);
	EmitInvariant(mChecked->symbol->owner, self);
}

void CodeGen::EmitIf(const IfStatement& stmt)
{
	if (stmt.staticResult != -1) {
		const Statement* taken = stmt.staticResult == 1 ? stmt.thenBranch.get() : stmt.elseBranch.get();
		if (taken)
			EmitStatement(*taken);
		return;
	}

	llvm::Value* condition = Expr(*stmt.condition);
	llvm::BasicBlock* thenBlock = Block("if.then");
	llvm::BasicBlock* mergeBlock = Block("if.end");
	llvm::BasicBlock* elseBlock = stmt.elseBranch ? Block("if.else") : mergeBlock;
	mBuilder.CreateCondBr(condition, thenBlock, elseBlock);

	mBuilder.SetInsertPoint(thenBlock);
	EmitStatement(*stmt.thenBranch);
	if (!Terminated())
		mBuilder.CreateBr(mergeBlock);

	if (stmt.elseBranch) {
		mBuilder.SetInsertPoint(elseBlock);
		EmitStatement(*stmt.elseBranch);
		if (!Terminated())
			mBuilder.CreateBr(mergeBlock);
	}

	mBuilder.SetInsertPoint(mergeBlock);
}

void CodeGen::EmitWhile(const WhileStatement& stmt)
{
	llvm::BasicBlock* conditionBlock = Block("while.cond");
	llvm::BasicBlock* bodyBlock = Block("while.body");
	llvm::BasicBlock* endBlock = Block("while.end");
	mBuilder.CreateBr(conditionBlock);

	mBuilder.SetInsertPoint(conditionBlock);
	llvm::Value* condition = Expr(*stmt.condition);
	auto* constant = llvm::dyn_cast<llvm::ConstantInt>(condition);
	if (constant && constant->isOne())
		mBuilder.CreateBr(bodyBlock);
	else
		mBuilder.CreateCondBr(condition, bodyBlock, endBlock);

	mBuilder.SetInsertPoint(bodyBlock);
	mLoops.push_back({ conditionBlock, endBlock });
        mLoopTryBase.push_back(mThrows.size());
	EmitStatement(*stmt.body);
        mLoopTryBase.pop_back();
	mLoops.pop_back();
	if (!Terminated())
		mBuilder.CreateBr(conditionBlock);

	mBuilder.SetInsertPoint(endBlock);
}

void CodeGen::EmitFor(const ForStatement& stmt)
{
	if (stmt.init)
		EmitStatement(*stmt.init);

	llvm::BasicBlock* conditionBlock = Block("for.cond");
	llvm::BasicBlock* bodyBlock = Block("for.body");
	llvm::BasicBlock* stepBlock = Block("for.step");
	llvm::BasicBlock* endBlock = Block("for.end");
	mBuilder.CreateBr(conditionBlock);

	mBuilder.SetInsertPoint(conditionBlock);
	mBuilder.CreateCondBr(Expr(*stmt.condition), bodyBlock, endBlock);

	mBuilder.SetInsertPoint(bodyBlock);
	mLoops.push_back({ stepBlock, endBlock });
        mLoopTryBase.push_back(mThrows.size());
	EmitStatement(*stmt.body);
        mLoopTryBase.pop_back();
	mLoops.pop_back();
	if (!Terminated())
		mBuilder.CreateBr(stepBlock);

	mBuilder.SetInsertPoint(stepBlock);
	if (stmt.step)
		EmitStatement(*stmt.step);
	mBuilder.CreateBr(conditionBlock);

	mBuilder.SetInsertPoint(endBlock);
}

void CodeGen::EmitForRange(const ForRange& stmt)
{
	if (!stmt.end) {
		const Type* elementType = stmt.start->type->element;
		llvm::Type* elementTy = LowerType(elementType, stmt.line, stmt.column);
		llvm::Type* integer = mBuilder.getInt64Ty();
		ArrayHeader();

		llvm::Value* array = Expr(*stmt.start);
		llvm::AllocaInst* index = EntryAlloca(integer, "each.i");
		llvm::AllocaInst* item = EntryAlloca(elementTy, stmt.name);
		mBuilder.CreateStore(mBuilder.getInt64(0), index);
		mLocals[stmt.symbolId] = item;

		llvm::BasicBlock* checkBlock = Block("each.check");
		llvm::BasicBlock* bodyBlock = Block("each.body");
		llvm::BasicBlock* stepBlock = Block("each.step");
		llvm::BasicBlock* endBlock = Block("each.end");
		mBuilder.CreateBr(checkBlock);

		mBuilder.SetInsertPoint(checkBlock);
		llvm::Value* i = mBuilder.CreateLoad(integer, index);
		mBuilder.CreateCondBr(mBuilder.CreateICmpSLT(i, ArrayLength(array)), bodyBlock, endBlock);

		mBuilder.SetInsertPoint(bodyBlock);
		llvm::Value* place = mBuilder.CreateGEP(elementTy, ArrayDataPtr(array), { i });
		mBuilder.CreateStore(mBuilder.CreateLoad(elementTy, place), item);
		mLoops.push_back({ stepBlock, endBlock });
        mLoopTryBase.push_back(mThrows.size());
		EmitStatement(*stmt.body);
                mLoopTryBase.pop_back();
		mLoops.pop_back();
		if (!Terminated())
			mBuilder.CreateBr(stepBlock);

		mBuilder.SetInsertPoint(stepBlock);
		llvm::Value* current = mBuilder.CreateLoad(integer, index);
		mBuilder.CreateStore(mBuilder.CreateAdd(current, mBuilder.getInt64(1)), index);
		mBuilder.CreateBr(checkBlock);

		mBuilder.SetInsertPoint(endBlock);
		return;
	}

	llvm::Value* start = Expr(*stmt.start);
	llvm::Value* end = Expr(*stmt.end);

	llvm::AllocaInst* counter = EntryAlloca(mBuilder.getInt64Ty(), stmt.name);
	mBuilder.CreateStore(start, counter);
	mLocals[stmt.symbolId] = counter;

	llvm::BasicBlock* checkBlock = Block("range.check");
	llvm::BasicBlock* bodyBlock = Block("range.body");
	llvm::BasicBlock* stepBlock = Block("range.step");
	llvm::BasicBlock* nextBlock = Block("range.next");
	llvm::BasicBlock* endBlock = Block("range.end");
	mBuilder.CreateBr(checkBlock);
	mBuilder.SetInsertPoint(checkBlock);
	llvm::Value* first = mBuilder.CreateLoad(mBuilder.getInt64Ty(), counter);
	mBuilder.CreateCondBr(mBuilder.CreateICmpSLE(first, end), bodyBlock, endBlock);

	mBuilder.SetInsertPoint(bodyBlock);
	mLoops.push_back({ stepBlock, endBlock });
        mLoopTryBase.push_back(mThrows.size());
	EmitStatement(*stmt.body);
        mLoopTryBase.pop_back();
	mLoops.pop_back();
	if (!Terminated())
		mBuilder.CreateBr(stepBlock);

	mBuilder.SetInsertPoint(stepBlock);
	llvm::Value* current = mBuilder.CreateLoad(mBuilder.getInt64Ty(), counter);
	mBuilder.CreateCondBr(mBuilder.CreateICmpSLT(current, end), nextBlock, endBlock);

	mBuilder.SetInsertPoint(nextBlock);
	mBuilder.CreateStore(mBuilder.CreateAdd(current, mBuilder.getInt64(1)), counter);
	mBuilder.CreateBr(bodyBlock);

	mBuilder.SetInsertPoint(endBlock);
}

void CodeGen::EmitReturn(const ReturnStatement& stmt)
{

        const std::size_t tryBase = 0;
        if (stmt.value) {
                llvm::Value* result = Expr(*stmt.value);
                EmitExitUnwind(tryBase);
                EmitExitCheck();
                mBuilder.CreateRet(result);
        }
        else {
                EmitExitUnwind(tryBase);
		EmitExitCheck();
		mBuilder.CreateRetVoid();
}
}

llvm::CallInst* CodeGen::SetjmpCall(llvm::Value* buffer)
{
        llvm::FunctionCallee setjmp = mModule->getOrInsertFunction(
                "__sigsetjmp",
                llvm::FunctionType::get(mBuilder.getInt32Ty(), { mBuilder.getPtrTy(), mBuilder.getInt32Ty() }, false)
        );
        return mBuilder.CreateCall(setjmp, { buffer, mBuilder.getInt32(0) });
}

void CodeGen::EmitThrow(const ThrowStatement& stmt)
{
        StoreLine(stmt.line);
        SetLoc(stmt.line, stmt.column);

        const Type* thrownType = stmt.value->type;
        llvm::Value* value = Expr(*stmt.value);
        llvm::Type* ptr = mBuilder.getPtrTy();

        if (thrownType == mTypes.String()) {
                mBuilder.CreateCall(
                        mModule->getOrInsertFunction(
								"bl_throw_error",
								llvm::FunctionType::get(mBuilder.getVoidTy(), { ptr }, false)
                        ),
						{ value }
                );
        }
        else if (thrownType->kind == TypeKind::Class) {
				llvm::Value* message = MessageOf(thrownType, value, stmt.line, stmt.column);
                mBuilder.CreateCall(
                        mModule->getOrInsertFunction(
								"bl_throw_value",
								llvm::FunctionType::get(mBuilder.getVoidTy(), { ptr, ptr, ptr }, false)
                        ),
						{ value, mBuilder.CreateGlobalString(thrownType->name), message }
                );
        }
        else {
                llvm::StructType* structType = StructFor(thrownType, stmt.line, stmt.column);
				llvm::Value* message = MessageOf(thrownType, value, stmt.line, stmt.column);
                llvm::Value* exception = mBuilder.CreateCall(
                        mModule->getOrInsertFunction(
                                "bl_alloc",
                                llvm::FunctionType::get(ptr, { mBuilder.getInt64Ty() }, false)
                        ),
                        { SizeOf(structType) }
                );
                mBuilder.CreateStore(value, exception);
                mBuilder.CreateCall(
                        mModule->getOrInsertFunction(
								"bl_throw_value",
								llvm::FunctionType::get(mBuilder.getVoidTy(), { ptr, ptr, ptr }, false)
                        ),
						{ exception, mBuilder.CreateGlobalString(thrownType->name), message }
                );
        }
        mBuilder.CreateUnreachable();
}


void CodeGen::EmitExitUnwind(std::size_t base)
{
        for (std::size_t i = mThrows.size(); i-- > base;) {
                ThrowFrame& frame = mThrows[i];
                mBuilder.CreateCall(
                        mModule->getOrInsertFunction(
                                "bl_pop_frames",
                                llvm::FunctionType::get(mBuilder.getVoidTy(), { mBuilder.getInt64Ty() }, false)
                        ),
                        { mBuilder.getInt64(1) }
                );
                if (frame.finallyBody)
                        EmitStatement(*frame.finallyBody);
        }
}

void CodeGen::EmitTry(const TryStatement& stmt)
{
        llvm::Type* ptr = mBuilder.getPtrTy();
        const std::size_t frameCount = mThrows.size();

        llvm::Value* buffer = mBuilder.CreateCall(
                mModule->getOrInsertFunction(
                        "bl_push_jump",
                        llvm::FunctionType::get(ptr, { }, false)
                ),
                { }
        );

        llvm::CallInst* jumped = SetjmpCall(buffer);

        llvm::BasicBlock* bodyBlock = Block("try.body");
        llvm::BasicBlock* dispatch = Block("try.dispatch");
        mBuilder.CreateCondBr(
                mBuilder.CreateICmpEQ(jumped, mBuilder.getInt32(0)),
                bodyBlock,
                dispatch
        );

        ThrowFrame frame;
        frame.catchDispatch = dispatch;
        frame.finallyBody = stmt.finallyBody.get();
        mThrows.push_back(std::move(frame));

        mBuilder.SetInsertPoint(bodyBlock);
        EmitStatement(*stmt.tryBody);
        bool bodyTerminated = Terminated();

        llvm::BasicBlock* afterCatches = Block("try.end");
        if (!bodyTerminated) {
                mBuilder.CreateCall(
                        mModule->getOrInsertFunction(
                                "bl_pop_frames",
                                llvm::FunctionType::get(mBuilder.getVoidTy(), { mBuilder.getInt64Ty() }, false)
                        ),
                        { mBuilder.getInt64(1) }
                );
                mBuilder.CreateBr(afterCatches);
        }

        mBuilder.SetInsertPoint(dispatch);
        mBuilder.CreateCall(
                mModule->getOrInsertFunction(
                        "bl_pop_frames",
                        llvm::FunctionType::get(mBuilder.getVoidTy(), { mBuilder.getInt64Ty() }, false)
                ),
                { mBuilder.getInt64(1) }
        );
        llvm::Value* exception = mBuilder.CreateCall(
                mModule->getOrInsertFunction(
                        "bl_current_exception",
                        llvm::FunctionType::get(ptr, { }, false)
                ),
                { }
        );

        llvm::BasicBlock* nextBlock = dispatch;
        for (std::size_t i = 0; i < stmt.catches.size(); i++) {
                const CatchClause& clause = stmt.catches[i];
                const bool catchAll = clause.typeName.empty();
				const Type* catchType = clause.type ? clause.type : mTypes.ErrorType();

                llvm::BasicBlock* current = nextBlock;
                llvm::BasicBlock* handleBlock = Block("catch.body");
                nextBlock = Block("catch.next");

                mBuilder.SetInsertPoint(current);
				if (catchAll || catchType == mTypes.String()) {
						mBuilder.CreateBr(handleBlock);
				}
				else {
                llvm::Value* matches = mBuilder.CreateCall(
                        mModule->getOrInsertFunction(
                                "bl_exception_matches",
                                llvm::FunctionType::get(mBuilder.getInt1Ty(), { ptr }, false)
                        ),
								{ mBuilder.CreateGlobalString(catchType->name) }
                );
                mBuilder.CreateCondBr(matches, handleBlock, nextBlock);
				}

                mBuilder.SetInsertPoint(handleBlock);

                llvm::Type* valueTy = LowerType(catchType, clause.line, clause.column);
                llvm::AllocaInst* slot = EntryAlloca(valueTy, clause.name);
                if (catchAll) {
						mBuilder.CreateStore(
								mBuilder.CreateCall(
										mModule->getOrInsertFunction(
												"bl_current_error",
												llvm::FunctionType::get(mBuilder.getPtrTy(), { }, false)
										),
										{ }
								),
								slot
						);
				}
				else if (catchType == mTypes.String()) {
						mBuilder.CreateStore(
								mBuilder.CreateCall(
                                mModule->getOrInsertFunction(
                                        "bl_exception_text",
                                        llvm::FunctionType::get(mBuilder.getPtrTy(), { }, false)
                                ),
                                { }
								),
								slot
                        );
                }
				else if (catchType->kind == TypeKind::Class)
                        mBuilder.CreateStore(exception, slot);
                else
                        mBuilder.CreateStore(mBuilder.CreateLoad(valueTy, exception), slot);
                mLocals[clause.symbolId] = slot;

                mBuilder.CreateCall(
                        mModule->getOrInsertFunction(
                                "bl_clear_exception",
                                llvm::FunctionType::get(mBuilder.getVoidTy(), { }, false)
                        ),
                        { }
                );

                EmitStatement(*clause.body);

                if (!Terminated())
                        mBuilder.CreateBr(afterCatches);
        }

        mBuilder.SetInsertPoint(nextBlock);
        mBuilder.CreateCall(
                mModule->getOrInsertFunction(
                        "bl_rethrow",
                        llvm::FunctionType::get(mBuilder.getVoidTy(), { }, false)
                ),
                { }
        );
        mBuilder.CreateUnreachable();

        mThrows.pop_back();

        mBuilder.SetInsertPoint(afterCatches);

        if (stmt.finallyBody)
                EmitStatement(*stmt.finallyBody);
        (void)frameCount;
}

llvm::Value* CodeGen::Place(const Expression& target)
{
	if (auto* member = dynamic_cast<const MemberExpr*>(&target)) {
		if (member->constant || member->fieldIndex < 0)
			Unsupported(member->line, member->column, "assigning to this member");
		return FieldPlace(*member);
	}

	if (auto* index = dynamic_cast<const IndexExpr*>(&target)) {
		if (index->userOperator)
			Unsupported(index->line, index->column, "assigning through operator[]");
		return ElementPlace(*index);
	}

	auto* ident = dynamic_cast<const IdentExpr*>(&target);
	if (!ident)
		Unsupported(target.line, target.column, "assigning to this expression");

	llvm::Value* slot = Slot(*ident);
	if (mElementRefs.count(ident->symbolId))
		return ResolveRef(slot, ident->line);
	if (mRefs.count(ident->symbolId))
		return mBuilder.CreateLoad(mBuilder.getPtrTy(), slot);
	return slot;
}

llvm::Value* CodeGen::Slot(const IdentExpr& ident)
{
	auto global = mGlobals.find(ident.symbolId);
	if (global != mGlobals.end())
		return global->second;

	auto local = mLocals.find(ident.symbolId);
	if (local != mLocals.end())
		return local->second;

	Unsupported(ident.line, ident.column, "the name '" + ident.name + "'");
}

void CodeGen::Rebind(const Expression& ref, const Expression& target)
{
	const auto& name = static_cast<const IdentExpr&>(ref);
	if (mElementRefs.count(name.symbolId)) {
		llvm::Value* bound = mBuilder.CreateLoad(RefType(), BindRef(target));
		mBuilder.CreateStore(bound, Slot(name));
		return;
	}
	llvm::Value* place = Place(target);
	mBuilder.CreateStore(place, Slot(name));
}

llvm::StructType* CodeGen::RefType()
{
	// Mirrors struct BlRef in Runtime.h.
	llvm::Type* ptr = mBuilder.getPtrTy();
	llvm::Type* integer = mBuilder.getInt64Ty();
	return llvm::StructType::get(mBuilder.getContext(), { ptr, ptr, integer, integer, integer });
}

bool CodeGen::MayMove(const Expression& target) const
{
	if (auto* ident = dynamic_cast<const IdentExpr*>(&target))
		return mElementRefs.count(ident->symbolId) > 0;
	if (auto* index = dynamic_cast<const IndexExpr*>(&target))
		return !index->userOperator;
	if (auto* member = dynamic_cast<const MemberExpr*>(&target))
		return !member->constant && member->fieldIndex >= 0 && member->object->type->kind == TypeKind::Struct
			&& IsPlace(*member->object) && MayMove(*member->object);
	return false;
}

llvm::Value* CodeGen::BindRef(const Expression& target)
{
	llvm::StructType* refType = RefType();

	if (auto* member = dynamic_cast<const MemberExpr*>(&target); member && MayMove(target)) {
		const Type* objType = member->object->type;
		llvm::StructType* type = StructFor(objType, member->line, member->column);
		unsigned fieldIndex = member->fieldIndex;
		auto mapIt = mStructFieldIndexMap.find(objType);
		if (mapIt != mStructFieldIndexMap.end() && fieldIndex < mapIt->second.size())
			fieldIndex = mapIt->second[fieldIndex];

		llvm::Value* ref = BindRef(*member->object);
		if (mWatched.count(member) && mInvariants.count(objType)) {
			llvm::AllocaInst* object = EntryAlloca(refType, "ref.object");
			mBuilder.CreateStore(mBuilder.CreateLoad(refType, ref), object);
			mPendingTouched.push_back({ objType, object });
		}

		llvm::Value* baseSlot = mBuilder.CreateStructGEP(refType, ref, 0);
		llvm::Value* base = mBuilder.CreateLoad(mBuilder.getPtrTy(), baseSlot);
		mBuilder.CreateStore(mBuilder.CreateStructGEP(type, base, fieldIndex), baseSlot);

		llvm::Value* offsetSlot = mBuilder.CreateStructGEP(refType, ref, 4);
		llvm::Value* offset = mBuilder.CreateLoad(mBuilder.getInt64Ty(), offsetSlot);
		llvm::Value* field = mBuilder.CreatePtrToInt(
			mBuilder.CreateStructGEP(type, llvm::ConstantPointerNull::get(mBuilder.getPtrTy()), fieldIndex),
			mBuilder.getInt64Ty());
		mBuilder.CreateStore(mBuilder.CreateAdd(offset, field), offsetSlot);
		return ref;
	}

	llvm::AllocaInst* ref = EntryAlloca(refType, "ref");

	if (auto* ident = dynamic_cast<const IdentExpr*>(&target); ident && MayMove(target)) {
		mBuilder.CreateStore(mBuilder.CreateLoad(refType, Slot(*ident)), ref);
		return ref;
	}

	mBuilder.CreateStore(llvm::Constant::getNullValue(refType), ref);
	auto set = [&](unsigned field, llvm::Value* value) {
		mBuilder.CreateStore(value, mBuilder.CreateStructGEP(refType, ref, field));
	};

	if (auto* index = dynamic_cast<const IndexExpr*>(&target); index && !index->userOperator) {
		llvm::Type* elementType = LowerType(index->type, index->line, index->column);
		ArrayHeader();
		llvm::Value* array = Expr(*index->object);
		llvm::Value* position = Expr(*index->index);
		GuardPanic(mBuilder.CreateICmpUGE(position, ArrayLength(array)), "index out of range", index->line);
		set(1, array);
		set(2, position);
		set(3, SizeOf(elementType));
		return ref;
	}

	set(0, Place(target));
	return ref;
}

llvm::Value* CodeGen::ResolveRef(llvm::Value* ref, int line)
{
	return RuntimeCall("bl_ref_resolve", mBuilder.getPtrTy(), { ref, mBuilder.getInt32(line) });
}

llvm::Value* CodeGen::Expr(const Expression& expr)
{
	if (auto* number = dynamic_cast<const IntExpr*>(&expr))
		return mBuilder.getInt64(static_cast<std::uint64_t>(number->value));

	if (auto* number = dynamic_cast<const FloatExpr*>(&expr))
		return llvm::ConstantFP::get(mBuilder.getDoubleTy(), number->value);

	if (auto* flag = dynamic_cast<const BoolExpr*>(&expr)) {
		return mBuilder.getInt1(flag->value);
	}

	if (dynamic_cast<const NullExpr*>(&expr)) {
		return mBuilder.getInt8(0);
	}

	if (auto* ident = dynamic_cast<const IdentExpr*>(&expr)) {
		if (ident->constant)
			return EmitConstant(*ident->constant, ident->line, ident->column);
		if (ident->function)
			return FunctionFor(*ident->function, ident->line, ident->column);
		llvm::Type* type = LowerType(ident->type, ident->line, ident->column);
		return mBuilder.CreateLoad(type, Place(*ident));
	}

	if (auto* member = dynamic_cast<const MemberExpr*>(&expr)) {
		return EmitMember(*member);
	}

        if (auto* enumValue = dynamic_cast<const EnumValueExpr*>(&expr))
                return mBuilder.getInt64(static_cast<std::uint64_t>(enumValue->value));

	if (auto* unary = dynamic_cast<const UnaryExpr*>(&expr))
		return EmitUnary(*unary);

	if (auto* binary = dynamic_cast<const BinaryExpr*>(&expr))
		return EmitBinary(*binary);

	if (auto* call = dynamic_cast<const CallExpr*>(&expr))
		return EmitCall(*call);

	if (auto* cast = dynamic_cast<const CastExpr*>(&expr))
		return EmitCast(*cast);

	if (auto* text = dynamic_cast<const StringExpr*>(&expr))
		return StringConstant(text->text);

	if (auto* interp = dynamic_cast<const InterpolatedExpr*>(&expr))
		return EmitInterpolated(*interp);

	if (auto* tern = dynamic_cast<const TernaryExpr*>(&expr))
		return EmitTernary(*tern);

	if (auto* nc = dynamic_cast<const NullCoalesceExpr*>(&expr))
		return EmitNullCoalesce(*nc);

	if (auto* nam = dynamic_cast<const NullAwareMemberExpr*>(&expr))
		return EmitNullAwareMember(*nam);

	if (auto* sl = dynamic_cast<const StructLiteralExpr*>(&expr))
		return EmitStructLiteral(*sl);

	if (auto* array = dynamic_cast<const ArrayExpr*>(&expr))
		return EmitArray(*array);

	if (auto* index = dynamic_cast<const IndexExpr*>(&expr))
		return EmitIndex(*index);

	Unsupported(expr.line, expr.column, "this expression");
}

llvm::Value* CodeGen::EmitArray(const ArrayExpr& array)
{
	llvm::Type* elementType = LowerType(array.type->element, array.line, array.column);
	StoreLine(array.line);
	SetLoc(array.line, array.column);
	llvm::Value* result = NewArray(elementType, mBuilder.getInt64(array.elements.size()));

	llvm::Value* data = ArrayDataPtr(result);
	for (std::size_t i = 0; i < array.elements.size(); i++) {
		llvm::Value* value = Expr(*array.elements[i]);
		mBuilder.CreateStore(value, mBuilder.CreateGEP(elementType, data, { mBuilder.getInt64(i) }));
	}
	return result;
}

llvm::Value* CodeGen::EmitIndex(const IndexExpr& index)
{
	if (index.object->type == mTypes.String()) {
		llvm::Value* text = Expr(*index.object);
		llvm::Value* position = Expr(*index.index);
		StoreLine(index.line);
		return RuntimeCall("bl_str_at", mBuilder.getPtrTy(), { text, position });
	}

	if (index.userOperator) {
		llvm::Value* object = Expr(*index.object);
		llvm::Value* position = Expr(*index.index);
		return CallUser(*index.userOperator, { object, position }, index.line, index.column);
	}

	llvm::Type* type = LowerType(index.type, index.line, index.column);
	return mBuilder.CreateLoad(type, ElementPlace(index));
}

llvm::Value* CodeGen::EmitMember(const MemberExpr& member)
{
	if (member.constant)
		return EmitConstant(*member.constant, member.line, member.column);
	if (member.fieldIndex == -2)
		return ArrayLength(Expr(*member.object));
	if (member.fieldIndex < 0)
		Unsupported(member.line, member.column, "member access");

	llvm::Type* type = LowerType(member.type, member.line, member.column);
	return mBuilder.CreateLoad(type, FieldPlace(member));
}

llvm::Value* CodeGen::EmitConstruct(const CallExpr& call)
{
	if (call.constructs->kind == TypeKind::Struct) {
		llvm::StructType* type = StructFor(call.constructs, call.line, call.column);
		llvm::Value* result = llvm::PoisonValue::get(type);

		const Type* structType = call.constructs;
		auto mapIt = mStructFieldIndexMap.find(structType);

		for (std::size_t i = 0; i < call.args.size(); i++) {
			unsigned llvmFieldIndex = static_cast<unsigned>(i);
			if (mapIt != mStructFieldIndexMap.end() && i < mapIt->second.size()) {
				llvmFieldIndex = mapIt->second[i];
			}
			result = mBuilder.CreateInsertValue(result, Expr(*call.args[i]), llvmFieldIndex);
		}
		EmitInvariant(call.constructs, result);
		return result;
	}

	llvm::StructType* type = StructFor(call.constructs, call.line, call.column);
	StoreLine(call.line);
	llvm::Value* raw = mBuilder.CreateCall(
		RuntimeFunction("bl_alloc", mBuilder.getPtrTy(), { mBuilder.getInt64Ty() }),
		{ SizeOf(type) }
	);
	llvm::Value* obj = raw;

	const std::vector<unsigned> fieldMap = mStructFieldIndexMap[call.constructs];
	for (std::size_t i = 0; i < call.constructs->fields.size(); i++) {
		const Type* fieldType = call.constructs->fields[i].type;
		if (fieldType->kind == TypeKind::Class || fieldType->kind == TypeKind::Function)
			continue;
		const unsigned index = i < fieldMap.size() ? fieldMap[i] : static_cast<unsigned>(i);
		mBuilder.CreateStore(
			ZeroValue(fieldType, call.line, call.column),
			mBuilder.CreateStructGEP(type, obj, index));
	}

	if (call.target) {
		std::vector<llvm::Value*> arguments;
		arguments.push_back(obj);
		for (const auto& argument : call.args)
			arguments.push_back(Expr(*argument));
		mBuilder.CreateCall(FunctionFor(*call.target, call.line, call.column), arguments);
	}
	return obj;
}

llvm::Value* CodeGen::EmitStructLiteral(const StructLiteralExpr& sl)
{
	StoreLine(sl.line);
	SetLoc(sl.line, sl.column);

	const Type* structType = sl.type;
	llvm::StructType* llvmStructType = StructFor(structType, sl.line, sl.column);
	llvm::Value* result = llvm::PoisonValue::get(llvmStructType);

	auto mapIt = mStructFieldIndexMap.find(sl.type);

	for (const NamedFieldInit& field : sl.fields) {
		unsigned sourceFieldIndex = 0;
		for (std::size_t i = 0; i < sl.type->fields.size(); i++) {
			if (sl.type->fields[i].name == field.name) {
				sourceFieldIndex = static_cast<unsigned>(i);
				break;
			}
		}

		unsigned llvmFieldIndex = sourceFieldIndex;
		if (mapIt != mStructFieldIndexMap.end() && sourceFieldIndex < mapIt->second.size()) {
			llvmFieldIndex = mapIt->second[sourceFieldIndex];
		}

		llvm::Value* value = Expr(*field.value);
		result = mBuilder.CreateInsertValue(result, value, llvmFieldIndex);
	}

	for (std::size_t i = 0; i < sl.type->fields.size(); i++) {
		bool provided = false;
		for (const NamedFieldInit& f : sl.fields) {
			if (f.name == sl.type->fields[i].name) {
				provided = true;
				break;
			}
		}
		if (!provided) {
			unsigned llvmFieldIndex = static_cast<unsigned>(i);
			if (mapIt != mStructFieldIndexMap.end() && i < mapIt->second.size()) {
				llvmFieldIndex = mapIt->second[i];
			}
			result = mBuilder.CreateInsertValue(result, ZeroValue(sl.type->fields[i].type, sl.line, sl.column), llvmFieldIndex);
		}
	}

	if (structType->kind == TypeKind::Struct)
		EmitInvariant(structType, result);
	return result;
}

llvm::Value* CodeGen::CallUser(
	const FunctionSymbol& function,
	const std::vector<llvm::Value*>& arguments,
	int line,
	int column)
{
	return mBuilder.CreateCall(FunctionFor(function, line, column), arguments);
}

bool CodeGen::IsPlace(const Expression& expr) const
{
	if (auto* ident = dynamic_cast<const IdentExpr*>(&expr))
		return !ident->constant;
	if (auto* member = dynamic_cast<const MemberExpr*>(&expr))
		return !member->constant && member->fieldIndex >= 0;
	if (auto* index = dynamic_cast<const IndexExpr*>(&expr))
		return !index->userOperator;
	return false;
}

llvm::Value* CodeGen::ObjectPlace(const Expression& object)
{
	if (IsPlace(object))
		return Place(object);

	llvm::Value* value = Expr(object);
	llvm::AllocaInst* slot = EntryAlloca(value->getType(), "tmp");
	mBuilder.CreateStore(value, slot);
	return slot;
}

llvm::Value* CodeGen::ElementPlace(const IndexExpr& index)
{
	llvm::Type* elementType = LowerType(index.type, index.line, index.column);
	ArrayHeader();

	llvm::Value* array = Expr(*index.object);
	llvm::Value* position = Expr(*index.index);
	llvm::Value* length = ArrayLength(array);
	GuardPanic(mBuilder.CreateICmpUGE(position, length), "index out of range", index.line);

	llvm::Value* data = ArrayDataPtr(array);
	return mBuilder.CreateGEP(elementType, data, { position });
}

llvm::Value* CodeGen::FieldPlace(const MemberExpr& member)
{
	const Type* objType = member.object->type;
	llvm::StructType* type = StructFor(objType, member.line, member.column);

	unsigned llvmFieldIndex = member.fieldIndex;
	auto mapIt = mStructFieldIndexMap.find(objType);
	if (mapIt != mStructFieldIndexMap.end() && member.fieldIndex < static_cast<int>(mapIt->second.size())) {
		llvmFieldIndex = mapIt->second[member.fieldIndex];
	}

	const bool watched = mWatched.count(&member) && mInvariants.count(objType);

	if (objType->kind == TypeKind::Class) {
		llvm::Value* classPtr = Expr(*member.object);
		GuardPanic(mBuilder.CreateIsNull(classPtr),
			"this " + objType->name + " was never given an object", member.line);
		if (watched)
			mTouched.push_back({ objType, classPtr });
		return mBuilder.CreateStructGEP(type, classPtr, llvmFieldIndex);
	}

	llvm::Value* base = ObjectPlace(*member.object);
	if (watched)
		mTouched.push_back({ objType, base });
	return mBuilder.CreateStructGEP(type, base, llvmFieldIndex);
}

llvm::Value* CodeGen::EmitConstant(const NativeConstant& constant, int line, int column)
{
	LowerType(constant.type, line, column);

	if (constant.type == mTypes.Int())
		return mBuilder.getInt64(static_cast<std::uint64_t>(constant.value.AsInt()));
	if (constant.type == mTypes.Float())
		return llvm::ConstantFP::get(mBuilder.getDoubleTy(), constant.value.AsFloat());
	return mBuilder.getInt1(constant.value.AsBool());
}

llvm::Value* CodeGen::EmitUnary(const UnaryExpr& unary)
{
	if (unary.userOperator)
		return CallUser(*unary.userOperator, { Expr(*unary.operand) }, unary.line, unary.column);
	LowerType(unary.type, unary.line, unary.column);

	llvm::Value* operand = Expr(*unary.operand);
	if (unary.op == "not")
		return mBuilder.CreateNot(operand);
	if (unary.type == mTypes.Float())
		return mBuilder.CreateFNeg(operand);
	return Checked(llvm::Intrinsic::ssub_with_overflow, mBuilder.getInt64(0), operand, unary.line);
}

llvm::Value* CodeGen::EmitBinary(const BinaryExpr& binary)
{
	if (binary.identity) {
		llvm::Value* left = Place(*binary.left);
		llvm::Value* right = Place(*binary.right);
		return binary.negated
			? mBuilder.CreateICmpNE(left, right)
			: mBuilder.CreateICmpEQ(left, right);
	}
	if (binary.userOperator) {
		llvm::Value* left = Expr(*binary.left);
		llvm::Value* right = Expr(*binary.right);
		llvm::Value* result = CallUser(*binary.userOperator, { left, right }, binary.line, binary.column);
		return binary.negated ? mBuilder.CreateNot(result) : result;
	}

	if (binary.op == "and" || binary.op == "or")
		return EmitLogic(binary);

	const Type* leftType = binary.left->type;
	const Type* rightType = binary.right->type;

	const bool leftIsNull = (leftType == mTypes.Null());
	const bool rightIsNull = (rightType == mTypes.Null());
	const bool eitherNull = leftIsNull || rightIsNull;

	if (eitherNull && (binary.op == "==" || binary.op == "!=")) {
		llvm::Value* leftVal = Expr(*binary.left);
		llvm::Value* rightVal = Expr(*binary.right);

		if (leftIsNull && rightIsNull) {
			return binary.op == "==" ? mBuilder.getInt1(true) : mBuilder.getInt1(false);
		}

		const Type* nonNullType = leftIsNull ? rightType : leftType;
		llvm::Value* nonNullVal = leftIsNull ? rightVal : leftVal;

		llvm::Value* cmpResult;
		if (nonNullType->kind == TypeKind::Nullable) {
			cmpResult = mBuilder.CreateExtractValue(nonNullVal, 0);
		}
		else if (nonNullType == mTypes.String() ||
				 nonNullType->kind == TypeKind::Array ||
				 nonNullType->kind == TypeKind::Class) {
			cmpResult = mBuilder.CreateICmpEQ(nonNullVal, llvm::ConstantPointerNull::get(mBuilder.getPtrTy()));
		}
		else {
			cmpResult = mBuilder.getInt1(false);
		}

		return binary.op == "==" ? cmpResult : mBuilder.CreateNot(cmpResult);
	}

	if (leftType->kind == TypeKind::Nullable && rightType->kind == TypeKind::Nullable
		&& (binary.op == "==" || binary.op == "!="))
	{
		llvm::Value* leftVal = Expr(*binary.left);
		llvm::Value* rightVal = Expr(*binary.right);
		const Type* inner = leftType->GetUnderlying();

		llvm::Value* leftNull = mBuilder.CreateExtractValue(leftVal, 0);
		llvm::Value* rightNull = mBuilder.CreateExtractValue(rightVal, 0);
		llvm::Value* leftInner = mBuilder.CreateExtractValue(leftVal, 1);
		llvm::Value* rightInner = mBuilder.CreateExtractValue(rightVal, 1);

		llvm::Value* sameValue = (inner == mTypes.String())
			? EmitStringOp("==", leftInner, rightInner)
			: Compare("==", inner, leftInner, rightInner);

		llvm::Value* bothNull = mBuilder.CreateAnd(leftNull, rightNull);
		llvm::Value* neitherNull = mBuilder.CreateAnd(mBuilder.CreateNot(leftNull), mBuilder.CreateNot(rightNull));
		llvm::Value* equal = mBuilder.CreateOr(bothNull, mBuilder.CreateAnd(neitherNull, sameValue));

		return binary.op == "==" ? equal : mBuilder.CreateNot(equal);
	}

	const Type* operandType = leftType;
	LowerType(operandType, binary.line, binary.column);

	llvm::Value* left = Expr(*binary.left);
	llvm::Value* right = Expr(*binary.right);

	const bool isCmp = binary.op == "<" || binary.op == "<=" ||
		binary.op == ">" || binary.op == ">=" ||
		binary.op == "==" || binary.op == "!=";
	if (operandType == mTypes.String())
		return EmitStringOp(binary.op, left, right);
	if (isCmp)
		return Compare(binary.op, operandType, left, right);
	return Arith(binary.op, operandType, left, right, binary.line);
}

llvm::Value* CodeGen::EmitLogic(const BinaryExpr& binary)
{
	const bool isAnd = binary.op == "and";

	llvm::Value* left = Expr(*binary.left);
	llvm::BasicBlock* leftBlock = mBuilder.GetInsertBlock();
	llvm::BasicBlock* rightBlock = Block(isAnd ? "and.rhs" : "or.rhs");
	llvm::BasicBlock* endBlock = Block(isAnd ? "and.end" : "or.end");
	if (isAnd)
		mBuilder.CreateCondBr(left, rightBlock, endBlock);
	else
		mBuilder.CreateCondBr(left, endBlock, rightBlock);

	mBuilder.SetInsertPoint(rightBlock);
	llvm::Value* right = Expr(*binary.right);
	llvm::BasicBlock* rightEnd = mBuilder.GetInsertBlock();
	mBuilder.CreateBr(endBlock);

	mBuilder.SetInsertPoint(endBlock);
	llvm::PHINode* result = mBuilder.CreatePHI(mBuilder.getInt1Ty(), 2);
	result->addIncoming(mBuilder.getInt1(!isAnd), leftBlock);
	result->addIncoming(right, rightEnd);
	return result;
}

llvm::Value* CodeGen::EmitCall(const CallExpr& call)
{
	if (call.constructs)
		return EmitConstruct(call);

	if (call.builtin == "pointTo") {
		Rebind(*static_cast<const MemberExpr&>(*call.callee).object, *call.args[0]);
		return nullptr;
	}

	if (!call.builtin.empty())
		return EmitBuiltin(call);

	if (!call.stringMethod.empty())
		return StringMethod(call);

	if (call.arrayMethod == "indexOf")
		return SearchArray(call);
	if (call.arrayMethod == "contains") {
		llvm::Value* at = SearchArray(call);
		return mBuilder.CreateICmpSGE(at, mBuilder.getInt64(0));
	}

	if (!call.arrayMethod.empty()) {
		auto* member = dynamic_cast<const MemberExpr*>(call.callee.get());
		llvm::Value* array = Expr(*member->object);
		const Type* elementType = member->object->type->element;
		std::vector<llvm::Value*> args;
		for (const auto& argument : call.args)
			args.push_back(Expr(*argument));
		return ArrayMethod(call.arrayMethod, array, args, elementType, call.line, call.column);
	}

	if (call.indirect)
		return EmitIndirectCall(call);

	if (!call.target)
		Unsupported(call.line, call.column, "this call");

	llvm::Function* callee = FunctionFor(*call.target, call.line, call.column);
	if (call.target->native)
		StoreLine(call.line);
	SetLoc(call.line, call.column);

	std::vector<llvm::Value*> arguments;
	if (call.target->isMethod) {
		auto* member = dynamic_cast<const MemberExpr*>(call.callee.get());
		if (!member)
			Unsupported(call.line, call.column, "method call without a target object");
		arguments.push_back(Expr(*member->object));
	}
	std::vector<std::pair<llvm::Value*, llvm::Value*>> elementArgs;
        for (std::size_t i = 0; i < call.args.size(); i++) {
                const std::size_t at = call.target->isMethod ? i + 1 : i;
                const Type* paramType = call.target->params[at];
                if (at < call.target->paramRefs.size() && call.target->paramRefs[at]) {
			if (MayMove(*call.args[i])) {
				llvm::Value* ref = BindRef(*call.args[i]);
				llvm::Value* address = ResolveRef(ref, call.line);
				elementArgs.push_back({ ref, address });
				arguments.push_back(address);
				continue;
			}
                        arguments.push_back(Place(*call.args[i]));
                        continue;
                }
                llvm::Value* argument = Expr(*call.args[i]);
                if (paramType->kind == TypeKind::Struct && paramType->isNative) {
                        llvm::StructType* slotType = StructFor(paramType, call.line, call.column);
                        llvm::AllocaInst* slot = EntryAlloca(slotType, "native.arg");
                        mBuilder.CreateStore(argument, slot);
                        argument = slot;
                }
                arguments.push_back(argument);
	}

        llvm::Value* result = mBuilder.CreateCall(callee, arguments);
	for (const auto& [ref, address] : elementArgs)
		RuntimeCall("bl_ref_check", mBuilder.getVoidTy(), { ref, address, mBuilder.getInt32(call.line) });
        if (call.target->returnType->kind == TypeKind::Struct && call.target->returnType->isNative) {
                llvm::StructType* slotType = StructFor(call.target->returnType, call.line, call.column);
                result = mBuilder.CreateLoad(slotType, result);
        }
        return result;
}

llvm::Value* CodeGen::EmitIndirectCall(const CallExpr& call)
{
	llvm::Value* callee = Expr(*call.callee);
	llvm::FunctionType* type = FunctionTypeFor(call.indirect, call.line, call.column);
	StoreLine(call.line);
	SetLoc(call.line, call.column);
	GuardPanic(mBuilder.CreateIsNull(callee), "this Function was never given a value", call.line);

	std::vector<llvm::Value*> arguments;
	for (const auto& argument : call.args)
		arguments.push_back(Expr(*argument));
	return mBuilder.CreateCall(type, callee, arguments);
}

llvm::Value* CodeGen::EmitCast(const CastExpr& cast)
{
	const Type* from = cast.expr->type;
	const Type* to = cast.type;
	LowerType(from, cast.line, cast.column);
	LowerType(to, cast.line, cast.column);

	llvm::Value* value = Expr(*cast.expr);
	if (from == to)
		return value;

	if (from == mTypes.Null()) {
		return ZeroValue(to, cast.line, cast.column);
	}

        if (from->kind == TypeKind::Nullable && to->kind == TypeKind::Enum)
                return mBuilder.CreateExtractValue(value, 1);

        if ((from->kind == TypeKind::Enum || to->kind == TypeKind::Enum)
                && from->kind != TypeKind::Nullable && to->kind != TypeKind::Nullable)
                return value;

	auto convert = [&](llvm::Value* piece, const Type* source, const Type* target) -> llvm::Value* {
		if (source == target)
			return piece;
		if (target == mTypes.Float())
			return mBuilder.CreateSIToFP(piece, mBuilder.getDoubleTy());

		return mBuilder.CreateIntrinsic(
			llvm::Intrinsic::fptosi_sat,
			{ mBuilder.getInt64Ty(), mBuilder.getDoubleTy() },
			{ piece }
		);
	};

	if (to->kind == TypeKind::Nullable) {
		const Type* targetInner = to->GetUnderlying();

		if (from->kind == TypeKind::Nullable) {
			llvm::Value* flag = mBuilder.CreateExtractValue(value, 0);
			llvm::Value* inner = convert(mBuilder.CreateExtractValue(value, 1), from->GetUnderlying(), targetInner);
			llvm::Value* result = llvm::PoisonValue::get(LowerType(to, cast.line, cast.column));
			result = mBuilder.CreateInsertValue(result, flag, 0);
			return mBuilder.CreateInsertValue(result, inner, 1);
		}
		return WrapNullable(to, convert(value, from, targetInner), cast.line, cast.column);
	}

	if (from->kind == TypeKind::Nullable)
		return convert(mBuilder.CreateExtractValue(value, 1), from->GetUnderlying(), to);

	return convert(value, from, to);
}

llvm::Value* CodeGen::EmitInterpolated(const InterpolatedExpr& interp)
{
	llvm::Value* result = nullptr;
	auto join = [&](llvm::Value* piece) {
		result = result ? EmitStringOp("+", result, piece) : piece;
	};

	for (std::size_t i = 0; i < interp.parts.size(); i++) {
		if (!interp.parts[i].empty())
			join(StringConstant(interp.parts[i]));
		if (i < interp.exprs.size())
			join(EmitText(*interp.exprs[i], interp.converters[i]));
	}

	return result ? result : StringConstant("");
}

llvm::Value* CodeGen::EmitTernary(const TernaryExpr& ternary)
{
	StoreLine(ternary.line);
	SetLoc(ternary.line, ternary.column);

	llvm::Value* cond_val = Expr(*ternary.condition);
	cond_val = mBuilder.CreateICmpNE(cond_val, llvm::ConstantInt::getFalse(mBuilder.getInt1Ty()));

	llvm::BasicBlock* then_block = Block("ternary.then");
	llvm::BasicBlock* else_block = Block("ternary.else");
	llvm::BasicBlock* merge_block = Block("ternary.merge");

	mBuilder.CreateCondBr(cond_val, then_block, else_block);

	mBuilder.SetInsertPoint(then_block);
	llvm::Value* then_val = Expr(*ternary.then_expr);
	llvm::BasicBlock* then_end = mBuilder.GetInsertBlock();
	if (!Terminated())
		mBuilder.CreateBr(merge_block);

	mBuilder.SetInsertPoint(else_block);
	llvm::Value* else_val = Expr(*ternary.else_expr);
	llvm::BasicBlock* else_end = mBuilder.GetInsertBlock();
	if (!Terminated())
		mBuilder.CreateBr(merge_block);

	mBuilder.SetInsertPoint(merge_block);
	llvm::PHINode* phi = mBuilder.CreatePHI(then_val->getType(), 2);
	phi->addIncoming(then_val, then_end);
	phi->addIncoming(else_val, else_end);

	return phi;
}

llvm::Value* CodeGen::EmitNullCoalesce(const NullCoalesceExpr& nc)
{
	StoreLine(nc.line);
	SetLoc(nc.line, nc.column);

	llvm::Value* leftVal = Expr(*nc.left);
	const Type* leftType = nc.left->type;

	llvm::Value* isNull;
	if (leftType->kind == TypeKind::Nullable) {
		isNull = mBuilder.CreateExtractValue(leftVal, 0);
	}
	else if (leftType == mTypes.String() ||
			 leftType->kind == TypeKind::Array ||
			 leftType->kind == TypeKind::Class) {
		isNull = mBuilder.CreateICmpEQ(leftVal, llvm::ConstantPointerNull::get(mBuilder.getPtrTy()));
	}
	else if (leftType == mTypes.Null()) {
		isNull = mBuilder.getInt1(true);
	}
	else {
		isNull = mBuilder.getInt1(false);
	}

	llvm::BasicBlock* thenBlock = Block("nc.then");
	llvm::BasicBlock* elseBlock = Block("nc.else");
	llvm::BasicBlock* mergeBlock = Block("nc.merge");

	mBuilder.CreateCondBr(isNull, thenBlock, elseBlock);

	mBuilder.SetInsertPoint(thenBlock);
	llvm::Value* thenVal = Expr(*nc.right);
	llvm::BasicBlock* thenEnd = mBuilder.GetInsertBlock();
	if (!Terminated())
		mBuilder.CreateBr(mergeBlock);

	mBuilder.SetInsertPoint(elseBlock);
	llvm::Value* elseVal;
	if (leftType->kind == TypeKind::Nullable && nc.type->kind != TypeKind::Nullable) {
		elseVal = mBuilder.CreateExtractValue(leftVal, 1);
	}
	else if (leftType == mTypes.Null()) {
		elseVal = ZeroValue(nc.type, nc.line, nc.column);
	}
	else {
		elseVal = leftVal;
	}
	llvm::BasicBlock* elseEnd = mBuilder.GetInsertBlock();
	if (!Terminated())
		mBuilder.CreateBr(mergeBlock);

	mBuilder.SetInsertPoint(mergeBlock);
	llvm::Type* resultType = LowerType(nc.type, nc.line, nc.column);
	llvm::PHINode* phi = mBuilder.CreatePHI(resultType, 2);
	phi->addIncoming(thenVal, thenEnd);
	phi->addIncoming(elseVal, elseEnd);

	return phi;
}

llvm::Value* CodeGen::EmitNullAwareMember(const NullAwareMemberExpr& nam)
{
	StoreLine(nam.line);
	SetLoc(nam.line, nam.column);

	llvm::Value* objectVal = Expr(*nam.object);
	const Type* objectType = nam.object->type;

	if (objectType == mTypes.Null())
		return ZeroValue(nam.type, nam.line, nam.column);

	llvm::Value* isNull;
	if (objectType->kind == TypeKind::Nullable) {
		isNull = mBuilder.CreateExtractValue(objectVal, 0);
	}
	else if (objectType == mTypes.String() ||
			 objectType->kind == TypeKind::Array ||
			 objectType->kind == TypeKind::Class) {
		isNull = mBuilder.CreateICmpEQ(objectVal, llvm::ConstantPointerNull::get(mBuilder.getPtrTy()));
	}
	else {
		isNull = mBuilder.getInt1(false);
	}

	llvm::BasicBlock* nullBlock = Block("nam.null");
	llvm::BasicBlock* notNullBlock = Block("nam.notnull");
	llvm::BasicBlock* mergeBlock = Block("nam.merge");

	mBuilder.CreateCondBr(isNull, nullBlock, notNullBlock);

	mBuilder.SetInsertPoint(nullBlock);
	llvm::Type* resultType = LowerType(nam.type, nam.line, nam.column);
	llvm::Value* nullVal = ZeroValue(nam.type, nam.line, nam.column);
	llvm::BasicBlock* nullEnd = mBuilder.GetInsertBlock();
	if (!Terminated())
		mBuilder.CreateBr(mergeBlock);

	mBuilder.SetInsertPoint(notNullBlock);
	const Type* actualType = (objectType->kind == TypeKind::Nullable) ? objectType->GetUnderlying() : objectType;
	llvm::Value* actualObjectVal = objectVal;
	if (objectType->kind == TypeKind::Nullable)
		actualObjectVal = mBuilder.CreateExtractValue(objectVal, 1);

	llvm::Value* memberVal;
	const Type* memberType = nam.type;
	if (nam.fieldIndex == -2) {
		memberVal = ArrayLength(actualObjectVal);
		memberType = mTypes.Int();
	}
	else if (nam.fieldIndex >= 0) {
		memberType = actualType->fields[nam.fieldIndex].type;
		llvm::Value* fieldPtr = FieldPlaceForNullAware(nam, actualObjectVal);
		memberVal = mBuilder.CreateLoad(LowerType(memberType, nam.line, nam.column), fieldPtr);
	}
	else {
		Unsupported(nam.line, nam.column, "null-aware member access");
		memberVal = llvm::Constant::getNullValue(resultType);
	}

	if (memberType != nam.type && nam.type->kind == TypeKind::Nullable)
		memberVal = WrapNullable(nam.type, memberVal, nam.line, nam.column);

	llvm::BasicBlock* notNullEnd = mBuilder.GetInsertBlock();
	if (!Terminated())
		mBuilder.CreateBr(mergeBlock);

	mBuilder.SetInsertPoint(mergeBlock);
	llvm::PHINode* phi = mBuilder.CreatePHI(resultType, 2);
	phi->addIncoming(nullVal, nullEnd);
	phi->addIncoming(memberVal, notNullEnd);

	return phi;
}

llvm::Value* CodeGen::FieldPlaceForNullAware(const NullAwareMemberExpr& member, llvm::Value* objectVal)
{
	const Type* objType = member.object->type;
	const Type* actualObjType = (objType->kind == TypeKind::Nullable) ? objType->GetUnderlying() : objType;
	llvm::StructType* type = StructFor(actualObjType, member.line, member.column);

	unsigned llvmFieldIndex = member.fieldIndex;
	auto mapIt = mStructFieldIndexMap.find(actualObjType);
	if (mapIt != mStructFieldIndexMap.end() && member.fieldIndex < static_cast<int>(mapIt->second.size())) {
		llvmFieldIndex = mapIt->second[member.fieldIndex];
	}

	if (actualObjType->kind == TypeKind::Class) {
		GuardPanic(mBuilder.CreateIsNull(objectVal),
			"this " + actualObjType->name + " was never given an object", member.line);
		return mBuilder.CreateStructGEP(type, objectVal, llvmFieldIndex);
	}

	llvm::AllocaInst* slot = EntryAlloca(type, "struct.tmp");
	mBuilder.CreateStore(objectVal, slot);
	return mBuilder.CreateStructGEP(type, slot, llvmFieldIndex);
}

llvm::Value* CodeGen::EmitText(const Expression& expr, const FunctionSymbol* converter)
{
	return ValueText(Expr(expr), expr.type, converter, expr.line, expr.column);
}

llvm::Value* CodeGen::ValueText(
	llvm::Value* value,
	const Type* type,
	const FunctionSymbol* converter,
	int line,
	int column)
{
	llvm::Type* ptr = mBuilder.getPtrTy();

	if (type->kind == TypeKind::Array)
		return ArrayText(value, type, converter, line, column);

	if (type->kind != TypeKind::Nullable) {
		if (converter)
			return mBuilder.CreateCall(FunctionFor(*converter, line, column), { value });
		if (type == mTypes.String())
			return value;
                if (type == mTypes.Int() || type->kind == TypeKind::Enum)
			return mBuilder.CreateCall(RuntimeFunction("prelude__toString__Int", ptr, { mBuilder.getInt64Ty() }), { value });
		if (type == mTypes.Float())
			return mBuilder.CreateCall(RuntimeFunction("prelude__toString__Float", ptr, { mBuilder.getDoubleTy() }), { value });

				bool hasMessage = false;
				for (const FieldInfo& field : type->fields) {
						if (field.name == "message" && field.type == mTypes.String()) {
								hasMessage = true;
								break;
						}
				}
				if (hasMessage)
						return MessageOf(type, value, line, column);

		return mBuilder.CreateCall(RuntimeFunction("prelude__toString__Bool", ptr, { mBuilder.getInt1Ty() }), { value });
	}

	llvm::Value* isNull = mBuilder.CreateExtractValue(value, 0);
	llvm::Value* inner = mBuilder.CreateExtractValue(value, 1);

	llvm::BasicBlock* nullBlock = Block("text.null");
	llvm::BasicBlock* valueBlock = Block("text.value");
	llvm::BasicBlock* mergeBlock = Block("text.merge");
	mBuilder.CreateCondBr(isNull, nullBlock, valueBlock);

	mBuilder.SetInsertPoint(nullBlock);
	llvm::Value* nullText = StringConstant("null");
	mBuilder.CreateBr(mergeBlock);

	mBuilder.SetInsertPoint(valueBlock);
	llvm::Value* valueText = ValueText(inner, type->GetUnderlying(), converter, line, column);
	llvm::BasicBlock* valueEnd = mBuilder.GetInsertBlock();
	mBuilder.CreateBr(mergeBlock);

	mBuilder.SetInsertPoint(mergeBlock);
	llvm::PHINode* phi = mBuilder.CreatePHI(ptr, 2);
	phi->addIncoming(nullText, nullBlock);
	phi->addIncoming(valueText, valueEnd);
	return phi;
}

llvm::Value* CodeGen::MessageOf(
		const Type* type,
		llvm::Value* value,
		int line,
		int column)
{
		unsigned fieldIndex = static_cast<unsigned>(type->fields.size());
		for (std::size_t i = 0; i < type->fields.size(); i++) {
				if (type->fields[i].name == "message" && type->fields[i].type == mTypes.String()) {
						fieldIndex = static_cast<unsigned>(i);
						break;
				}
		}
		if (fieldIndex >= type->fields.size())
				Unsupported(line, column, "a type without a String field 'message'");

		llvm::StructType* structType = StructFor(type, line, column);
		auto mapIt = mStructFieldIndexMap.find(type);
		if (mapIt != mStructFieldIndexMap.end() && fieldIndex < mapIt->second.size())
				fieldIndex = mapIt->second[fieldIndex];

		if (type->kind == TypeKind::Class) {
				return mBuilder.CreateLoad(
						mBuilder.getPtrTy(),
						mBuilder.CreateStructGEP(structType, value, fieldIndex)
				);
		}
		return mBuilder.CreateExtractValue(value, fieldIndex);
}

llvm::Value* CodeGen::ArrayText(
	llvm::Value* array,
	const Type* type,
	const FunctionSymbol* converter,
	int line,
	int column) {
	llvm::Type* ptr = mBuilder.getPtrTy();
	llvm::Type* integer = mBuilder.getInt64Ty();
	const Type* elementType = type->element;
	llvm::Type* elementTy = LowerType(elementType, line, column);
	ArrayHeader();

	llvm::Value* length = ArrayLength(array);
	llvm::Value* pieces = NewArray(ptr, length);
	llvm::AllocaInst* index = EntryAlloca(integer, "text.i");
	mBuilder.CreateStore(mBuilder.getInt64(0), index);

	llvm::BasicBlock* checkBlock = Block("text.check");
	llvm::BasicBlock* bodyBlock = Block("text.body");
	llvm::BasicBlock* endBlock = Block("text.end");
	mBuilder.CreateBr(checkBlock);

	mBuilder.SetInsertPoint(checkBlock);
	llvm::Value* i = mBuilder.CreateLoad(integer, index);
	mBuilder.CreateCondBr(mBuilder.CreateICmpSLT(i, length), bodyBlock, endBlock);

	mBuilder.SetInsertPoint(bodyBlock);
	llvm::Value* element = mBuilder.CreateLoad(
		elementTy,
		mBuilder.CreateGEP(elementTy, ArrayDataPtr(array), { i })
	);
	llvm::Value* piece = ValueText(element, elementType, converter, line, column);
	mBuilder.CreateStore(piece, mBuilder.CreateGEP(ptr, ArrayDataPtr(pieces), { i }));
	mBuilder.CreateStore(mBuilder.CreateAdd(i, mBuilder.getInt64(1)), index);
	mBuilder.CreateBr(checkBlock);

	mBuilder.SetInsertPoint(endBlock);
	llvm::Value* joined = RuntimeCall("bl_str_join", ptr, { pieces, StringConstant(", ") });
	llvm::Value* opened = EmitStringOp("+", StringConstant("["), joined);
	return EmitStringOp("+", opened, StringConstant("]"));
}

llvm::Value* CodeGen::EmitStringOp(const std::string& op, llvm::Value* left, llvm::Value* right)
{
	llvm::Type* ptr = mBuilder.getPtrTy();
	if (op == "+")
		return mBuilder.CreateCall(RuntimeFunction("bl_str_concat", ptr, { ptr, ptr }), { left, right });

	if (op != "==" && op != "!=") {
		llvm::Value* order = RuntimeCall("bl_str_compare", mBuilder.getInt64Ty(), { left, right });
		return Compare(op, mTypes.Int(), order, mBuilder.getInt64(0));
	}

	llvm::Value* same = mBuilder.CreateCall(
		RuntimeFunction("bl_str_eq", mBuilder.getInt1Ty(), { ptr, ptr }),
		{ left, right }
	);
	return op == "==" ? same : mBuilder.CreateNot(same);
}

llvm::Value* CodeGen::Arith(
	const std::string& op,
	const Type* type,
	llvm::Value* left,
	llvm::Value* right,
	int line)
{
	if (type == mTypes.Float()) {
		if (op == "+")
			return mBuilder.CreateFAdd(left, right);
		if (op == "-")
			return mBuilder.CreateFSub(left, right);
		if (op == "*")
			return mBuilder.CreateFMul(left, right);
		return mBuilder.CreateFDiv(left, right);
	}

	if (op == "+")
		return Checked(llvm::Intrinsic::sadd_with_overflow, left, right, line);
	if (op == "-")
		return Checked(llvm::Intrinsic::ssub_with_overflow, left, right, line);
	if (op == "*")
		return Checked(llvm::Intrinsic::smul_with_overflow, left, right, line);
	return DivMod(op == "/", left, right, line);
}

llvm::Value* CodeGen::Compare(
	const std::string& op,
	const Type* type,
	llvm::Value* left,
	llvm::Value* right)
{
	if (type == mTypes.Float()) {
		if (op == "<")
			return mBuilder.CreateFCmpOLT(left, right);
		if (op == "<=")
			return mBuilder.CreateFCmpOLE(left, right);
		if (op == ">")
			return mBuilder.CreateFCmpOGT(left, right);
		if (op == ">=")
			return mBuilder.CreateFCmpOGE(left, right);
		if (op == "==")
			return mBuilder.CreateFCmpOEQ(left, right);
		return mBuilder.CreateFCmpUNE(left, right);
	}

	if (op == "<")
		return mBuilder.CreateICmpSLT(left, right);
	if (op == "<=")
		return mBuilder.CreateICmpSLE(left, right);
	if (op == ">")
		return mBuilder.CreateICmpSGT(left, right);
	if (op == ">=")
		return mBuilder.CreateICmpSGE(left, right);
	if (op == "==")
		return mBuilder.CreateICmpEQ(left, right);
	return mBuilder.CreateICmpNE(left, right);
}

llvm::Value* CodeGen::Checked(
	llvm::Intrinsic::ID id,
	llvm::Value* left,
	llvm::Value* right,
	int line)
{
	llvm::Value* pair = mBuilder.CreateBinaryIntrinsic(id, left, right);
	llvm::Value* result = mBuilder.CreateExtractValue(pair, 0);
	llvm::Value* overflow = mBuilder.CreateExtractValue(pair, 1);
	GuardPanic(overflow, "integer overflow", line);
	return result;
}

llvm::Value* CodeGen::DivMod(
	bool isDivide,
	llvm::Value* left,
	llvm::Value* right,
	int line)
{
	GuardPanic(mBuilder.CreateICmpEQ(right, mBuilder.getInt64(0)), "division by zero", line);

	llvm::Value* isMinimum = mBuilder.CreateICmpEQ(
		left,
		mBuilder.getInt64(static_cast<std::uint64_t>(std::numeric_limits<long long>::min()))
	);
	llvm::Value* isMinusOne = mBuilder.CreateICmpEQ(
		right,
		llvm::ConstantInt::getSigned(mBuilder.getInt64Ty(), -1)
	);
	GuardPanic(mBuilder.CreateAnd(isMinimum, isMinusOne), "integer overflow", line);

	return isDivide ? mBuilder.CreateSDiv(left, right) : mBuilder.CreateSRem(left, right);
}

void CodeGen::GuardPanic(llvm::Value* condition, const std::string& message, int line)
{
	llvm::BasicBlock* failure = Block("panic");
	llvm::BasicBlock* success = Block("cont");
	mBuilder.CreateCondBr(condition, failure, success);

	mBuilder.SetInsertPoint(failure);
	mBuilder.CreateCall(
		PanicFunction(),
		{ mBuilder.CreateGlobalString(message), mBuilder.getInt32(line) }
	);
	mBuilder.CreateUnreachable();

	mBuilder.SetInsertPoint(success);
}

bool CodeGen::Owns(const Statement& statement) const
{
	if (!mSplit)
		return true;
	if (statement.file.empty())
		return mIsEntry;
	return statement.file == mOwnerFile;
}

void CodeGen::ConfigureSplit(
	const std::string& ownerFile,
	bool isEntry,
	const std::vector<std::string>& initNames,
	const std::string& ownInitName)
{
	mSplit = true;
	mOwnerFile = ownerFile;
	mIsEntry = isEntry;
	mInitNames = initNames;
	mOwnInitName = ownInitName;
}

namespace {

	std::string SanitizeTag(const std::string& file, std::size_t index)
	{
		std::string stem = std::filesystem::path(file).stem().string();
		std::string safe;
		for (char c : stem) {
			const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
				|| (c >= '0' && c <= '9') || c == '_';
			safe += keep ? c : '_';
		}
		if (safe.empty())
			safe = "m";
		return safe + "_" + std::to_string(index);
	}

}

bool GenerateModules(
	TypeTable& types,
	DiagnosticList& diags,
	std::vector<StatementPointer>& program,
	const std::string& entryFile,
	bool debug,
	unsigned jobs,
	const std::set<std::string>& skip,
	std::vector<SplitModule>& out,
	std::string& error)
{
	const std::vector<std::string> files = ProgramModuleFiles(program, entryFile);

	std::vector<std::string> initNames;
	initNames.reserve(files.size());
	for (std::size_t i = 0; i < files.size(); i++)
		initNames.push_back("bl_init_g_" + SanitizeTag(files[i], i));

	out.clear();
	out.resize(files.size());
	for (std::size_t i = 0; i < files.size(); i++)
		out[i].file = files[i];

	std::atomic<std::size_t> next(0);
	std::atomic<bool> failed(false);

	const auto worker = [&]() {
		for (;;) {
			const std::size_t index = next.fetch_add(1);
			if (index >= files.size() || failed.load())
				return;
			if (skip.count(files[index]))
				continue;

			CodeGen* codegen = new CodeGen(types, diags, files[index], debug);
			codegen->ConfigureSplit(
				files[index],
				files[index] == entryFile,
				initNames,
				initNames[index]);
			const bool ok = codegen->GenerateForModule(program);
			if (ok) {
				out[index].module = codegen->TakeModule();
				out[index].generator.reset(codegen);
			}
			else {
				delete codegen;
				if (!failed.exchange(true))
					error = "code generation failed for module '" + files[index] + "'";
			}
		}
	};

	const unsigned threads = std::max(1u, std::min(jobs ? jobs : 1u,
		static_cast<unsigned>(files.size() - std::min(skip.size(), files.size()))));
	if (threads <= 1) {
		worker();
	}
	else {
		std::vector<std::thread> pool;
		pool.reserve(threads);
		for (unsigned i = 0; i < threads; i++)
			pool.emplace_back(worker);
		for (auto& thread : pool)
			thread.join();
	}
	return !failed.load();
}

std::vector<std::string> ProgramModuleFiles(
	const std::vector<StatementPointer>& program,
	const std::string& entryFile)
{
	std::vector<std::string> files;
	std::set<std::string> seen;
	for (auto& statement : program) {
		std::string file = statement->file.empty() ? entryFile : statement->file;
		if (seen.insert(file).second)
			files.push_back(file);
	}
	if (seen.insert(entryFile).second)
		files.push_back(entryFile);
	return files;
}
