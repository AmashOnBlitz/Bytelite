#include "SemanticAnalyzer.h"
#include <algorithm>
#include <fstream>
#include <filesystem>
#include <cctype>

namespace {

	int EditDistance(const std::string& a, const std::string& b)
	{
		std::vector<int> prev(b.size() + 1);
		std::vector<int> cur(b.size() + 1);

		for (std::size_t j = 0; j <= b.size(); j++) prev[j] = static_cast<int>(j);

		for (std::size_t i = 1; i <= a.size(); i++) {
			cur[0] = static_cast<int>(i);
			for (std::size_t j = 1; j <= b.size(); j++) {
				int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
				cur[j] = std::min({ prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost });
			}
			prev = cur;
		}
		return prev[b.size()];
	}

	std::string ClosestName(const std::string& word, const std::vector<std::string>& options)
	{
		std::string best;
		int bestDistance = 3;
		for (const std::string& option : options) {
			int d = EditDistance(word, option);
			if (d < bestDistance) {
				bestDistance = d;
				best = option;
			}
		}
		return best;
	}

	std::string DidYouMean(const std::string& word, const std::vector<std::string>& options)
	{
		std::string best = ClosestName(word, options);
		if (best.empty()) return "";
		return "; did you mean '" + best + "'?";
	}

	bool MentionsAny(const std::string& pattern, const std::vector<std::string>& names)
	{
		std::size_t i = 0;
		while (i < pattern.size()) {
			if (std::isalpha(static_cast<unsigned char>(pattern[i])) || pattern[i] == '_') {
				const std::size_t start = i;
				while (i < pattern.size() && (std::isalnum(static_cast<unsigned char>(pattern[i])) || pattern[i] == '_'))
					i++;
				if (std::find(names.begin(), names.end(), pattern.substr(start, i - start)) != names.end())
					return true;
			}
			else {
				i++;
			}
		}
		return false;
	}

	std::string Plural(std::size_t count, const std::string& word)
	{
		return std::to_string(count) + " " + word + (count == 1 ? "" : "s");
	}

	std::string DescribeBindings(const std::vector<std::string>& typeParams, const TypeBindings& bindings)
	{
		std::string text;
		for (std::size_t i = 0; i < typeParams.size(); i++) {
			auto found = bindings.find(typeParams[i]);
			if (found == bindings.end()) continue;
			if (!text.empty()) text += ", ";
			text += typeParams[i] + " = " + found->second;
		}
		return text;
	}

	bool IsCategoryName(const std::string& name)
	{
                return name == "Array" || name == "Nullable" || name == "Numeric"
                        || name == "Struct" || name == "Class" || name == "Enum";
	}

	const int MAX_GENERIC_INSTANCES = 256;
}

SemanticAnalyzer::SemanticAnalyzer(
	TypeTable& types,
	NativeRegistry& natives,
	FunctionTable& functions,
	DiagnosticList& diags,
	const std::string& file)
	: mTypes(types), mNatives(natives), mFunctions(functions), mDiags(diags), mFile(file), mEntryFile(file)
{
	for (const NativeFunction& native : mNatives.Functions()) {
		FunctionSymbol symbol;
		symbol.name = native.name;
		symbol.library = native.library;
		symbol.params = native.params;
		symbol.returnType = native.returnType;
		symbol.native = &native;
		symbol.isMethod = native.isMethod;
		mFunctions.Add(symbol);
	}

	mImported.insert("prelude");
}

void SemanticAnalyzer::Error(int line, int column, const std::string& message)
{
	mDiags.Add(Stage::Semantic, mFile, line, column, message + mInstanceNote);
}

void SemanticAnalyzer::Warning(int line, int column, const std::string& message)
{
	mDiags.AddWarning(Stage::Semantic, mFile, line, column, message + mInstanceNote);
}

void SemanticAnalyzer::EnterFile(const Statement& stmt)
{
	mFile = stmt.file.empty() ? mEntryFile : stmt.file;
}

std::string SemanticAnalyzer::FrozenArray(const Expression* value) {
	while (value) {
		const Type* type = value->type;
		if (type && type->kind == TypeKind::Nullable)
			type = type->GetUnderlying();
		if (type && type->kind == TypeKind::Class) return "";

		if (auto* ident = dynamic_cast<const IdentExpr*>(value)) {
			const Symbol* symbol = Current().Lookup(ident->name);
			if (symbol && !symbol->isMutable)
				return ident->name;
			return "";
		}

		if (auto* member = dynamic_cast<const MemberExpr*>(value)) {
			const Type* owner = member->object ? member->object->type : nullptr;
			if (owner && owner->kind == TypeKind::Nullable) owner = owner->GetUnderlying();

			if (type && type->kind == TypeKind::Array
				&& owner && owner->IsUserType()
				&& member->fieldIndex >= 0
				&& member->fieldIndex < static_cast<int>(owner->fields.size())
				&& !owner->fields[member->fieldIndex].isMutable)
			{
				return member->name;
			}
			value = member->object.get();
		}
		else if (auto* index = dynamic_cast<const IndexExpr*>(value)) {
			value = index->object.get();
		}
		else if (auto* cast = dynamic_cast<const CastExpr*>(value))
			value = cast->expr.get();
		else break;
	}
	return "";
}

std::string SemanticAnalyzer::TypeList(const std::vector<const Type*>& types) const
{
	std::string text;
	for (std::size_t i = 0; i < types.size(); i++) {
		if (i > 0) text += ", ";
		text += types[i]->name;
	}
	return text;
}

std::string SemanticAnalyzer::ConversionHint(const Type* from, const Type* to) const
{
	if (from == mTypes.Float() && to == mTypes.Int())
		return "; use 'as Int' to cut off the decimals";
	if (from == mTypes.String() && to->IsNumeric())
		return "; use parseInt(...) or parseFloat(...) to read a number from text";
	if (to == mTypes.String() && (from->IsNumeric() || from == mTypes.Bool()))
		return "; use \"${x}\" or toString(x) to turn it into text";
	return "";
}

void SemanticAnalyzer::PushScope()
{
	Scope* parent = mScopes.empty() ? nullptr : mScopes.back().get();
	mScopes.push_back(std::make_unique<Scope>(parent));
}

void SemanticAnalyzer::PopScope()
{
	mScopes.pop_back();
}

Scope& SemanticAnalyzer::Current()
{
	return *mScopes.back();
}

bool SemanticAnalyzer::KnownLibrary(const std::string& name) const
{
	for (const NativeFunction& f : mNatives.Functions())
		if (f.library == name) return true;
	for (const NativeConstant& c : mNatives.Constants())
		if (c.library == name) return true;
	return false;
}

std::vector<std::string> SemanticAnalyzer::LibraryNames() const
{
	std::set<std::string> names;
	for (const NativeFunction& f : mNatives.Functions()) names.insert(f.library);
	for (const NativeConstant& c : mNatives.Constants()) names.insert(c.library);
	return std::vector<std::string>(names.begin(), names.end());
}

void SemanticAnalyzer::Analyze(std::vector<StatementPointer>& program)
{
	PushScope();

	DeclareImports(program);
        DeclareEnums(program);
	DeclareTypes(program);
	DeclareFields();
	DeclareFunctions(program);
	CheckClassInit();
	DeclareGlobals(program);

	CheckBodies(program);

	this->mFile = mEntryFile;

	bool hasMain = false;
	for (const FunctionSymbol* fn : mFunctions.FindByName("main")) {
		if (fn->library.empty()) { hasMain = true; break; }
	}
	if (!hasMain)
		Error(1, 1, "no 'main' function found; every program needs: fn main() -> Int { ... }");
}

void SemanticAnalyzer::DeclareImports(std::vector<StatementPointer>& program)
{
	for (auto& statement : program) {
		auto* imp = dynamic_cast<ImportStatement*>(statement.get());
		if (!imp) continue;
		EnterFile(*imp);

		if (imp->isCpp) {
			mCppHeaders.push_back(imp->isSystemHeader ? "<" + imp->path + ">" : "\"" + imp->path + "\"");
			continue;
		}

		if (imp->isUserModule) {
			mImported.insert(imp->path);
			continue;
		}

		if (!KnownLibrary(imp->path)) {
			Error(imp->line, imp->column,
				  "unknown library '" + imp->path + "'" + DidYouMean(imp->path, LibraryNames()));
			continue;
		}
		mImported.insert(imp->path);
	}
}

void SemanticAnalyzer::DeclareEnums(std::vector<StatementPointer>& program)
{
        for (auto& statement : program) {
                auto* decl = dynamic_cast<EnumDeclStatement*>(statement.get());
                if (!decl) continue;
                EnterFile(*decl);

                if (decl->isNative && mCppHeaders.empty()) {
                        Error(decl->line, decl->column,
                                  "'native Enum " + decl->name + "' needs a C++ header to bind to; add import cpp \"header.h\"; at the top of the file");
                        continue;
                }

                const Type* type = mTypes.DeclareEnum(decl->name, decl->isNative);
                if (!type) {
                        Error(decl->line, decl->column, "'" + decl->name + "' is already a type name");
                        continue;
                }

                std::set<std::string> seen;
                long long next = 0;
                for (EnumMember& member : decl->members) {
                        if (!seen.insert(member.name).second) {
                                Error(member.line, member.column,
                                          "Enum '" + decl->name + "' declares the value '" + member.name + "' twice");
                                continue;
                        }
                        if (member.hasValue) next = member.value;
                        mTypes.AddEnumValue(type, member.name, next);
                        next++;
                }
        }
}

void SemanticAnalyzer::DeclareTypes(std::vector<StatementPointer>& program)
{
	for (auto& statement : program) {
		auto* decl = dynamic_cast<TypeDeclStatement*>(statement.get());
		if (!decl) continue;
		EnterFile(*decl);

                const Type* type = decl->isNative
                        ? mTypes.DeclareNative(decl->name, decl->isClass)
                        : mTypes.DeclareUser(decl->name, decl->isClass);
		if (!type) {
			Error(decl->line, decl->column, "'" + decl->name + "' is already a type name");
			continue;
		}
		mDeclaredTypes.push_back({ decl, type });
	}
}

void SemanticAnalyzer::DeclareFields()
{
	for (auto& entry : mDeclaredTypes) {
		TypeDeclStatement* decl = entry.first;
		const Type* type = entry.second;
		EnterFile(*decl);

		std::set<std::string> seen;
		for (Field& field : decl->fields) {
			const Type* fieldType = ResolveType(field.typeName, field.line, field.column, false);

			if (!seen.insert(field.name).second) {
				Error(field.line, field.column,
					  "'" + decl->name + "' already has a field called '" + field.name + "'");
				continue;
			}

                        if (type->isNative && !IsNativeStructField(fieldType)) {
                                Error(field.line, field.column,
                                          "native Struct '" + decl->name + "': field '" + field.name + "' is " + fieldType->name
                                          + ", but a native Struct only takes Int, Float, String and native Enum fields");
                                continue;
                        }

			mTypes.AddField(type, field.name, fieldType, field.isMutable, field.isPrivate);
		}
	}

	for (auto& entry : mDeclaredTypes) {
		const Type* type = entry.second;
		if (type->kind != TypeKind::Struct) continue;
		EnterFile(*entry.first);

		for (const FieldInfo& field : type->fields) {
			if (ContainsByValue(field.type, type)) {
				Error(entry.first->line, entry.first->column,
					  "Struct '" + type->name + "' contains itself through field '" + field.name
					  + "'; use a Class for that");
				break;
			}
		}
	}

	for (auto& entry : mDeclaredTypes) {
		TypeDeclStatement* decl = entry.first;
		const Type* type = entry.second;
		EnterFile(*decl);

		for (Field& field : decl->fields) {
			if (!field.init) continue;

			const Type* fieldType = ResolveType(field.typeName, field.line, field.column, false);
			if (IsError(fieldType)) continue;

			const Type* initType = CheckExpr(field.init, fieldType);
			if (IsError(initType)) continue;

			if (!field.isMutable && initType == mTypes.Null()) {
				Error(field.init->line, field.init->column,
					  "cannot initialize immutable field '" + field.name + "' of '" + type->name + "' with null; use 'var' instead");
				continue;
			}

			if (!Coerce(field.init, fieldType)) {
				Error(field.init->line, field.init->column,
					  "field '" + field.name + "' of '" + type->name + "' is " + fieldType->name
					  + ", but its default value is " + initType->name + ConversionHint(initType, fieldType));
			}
		}
	}
}

bool SemanticAnalyzer::ContainsByValue(const Type* outer, const Type* wanted, int depth) const
{
	if (outer == wanted) return true;
	if (outer->kind != TypeKind::Struct) return false;
	if (depth > 50) return false;

	for (const FieldInfo& field : outer->fields) {
		if (ContainsByValue(field.type, wanted, depth + 1)) return true;
	}
	return false;
}

void SemanticAnalyzer::DeclareFunctions(std::vector<StatementPointer>& program)
{
	for (auto& statement : program) {
		auto* function = dynamic_cast<FunctionStatement*>(statement.get());
		if (!function) continue;
		EnterFile(*function);
		DeclareFunction(*function);
	}

	for (auto& entry : mDeclaredTypes) {
		EnterFile(*entry.first);
		for (auto& method : entry.first->methods) {
			auto* function = dynamic_cast<FunctionStatement*>(method.get());
			if (function) DeclareMethod(*function, entry.second);
		}
	}
}

void SemanticAnalyzer::CheckClassInit()
{
	for (auto& entry : mDeclaredTypes) {
		const Type* type = entry.second;
		if (type->kind != TypeKind::Class) continue;
		EnterFile(*entry.first);

		bool hasInit = false;
		for (const FunctionSymbol* fn : mFunctions.FindByName("init")) {
			if (fn->isMethod && fn->owner == type) {
				hasInit = true;
				break;
			}
		}
		if (!hasInit) {
			Error(entry.first->line, entry.first->column,
				  "Class '" + type->name + "' must declare 'fn init(...)'");
		}
	}
}

void SemanticAnalyzer::DeclareFunction(FunctionStatement& function)
{
	if (!function.typeParams.empty()) {
		DeclareGeneric(function);
		return;
	}

	if (function.isNative && mCppHeaders.empty()) {
		Error(function.line, function.column,
			  "'native fn " + function.name + "' needs a C++ header to bind to; add import cpp \"header.h\"; at the top of the file");
		return;
	}

	std::vector<const Type*> params;
	std::vector<bool> paramRefs;
	std::set<std::string> paramNames;
	bool ok = true;

	for (const Parameter& param : function.params) {
		const Type* type = ResolveType(param.typeName, function.line, function.column, false);
		if (IsError(type)) ok = false;
		if (!paramNames.insert(param.name).second) {
			Error(function.line, function.column,
				  "parameter '" + param.name + "' is declared twice in '" + function.name + "'");
			ok = false;
		}
		if (param.isRef && !IsError(type) && !CanPassByRef(type)) {
			Error(function.line, function.column,
				  "parameter '" + param.name + "' of '" + function.name + "' cannot be passed by reference: "
				  + type->name + " is a value that a reference cannot alias");
			ok = false;
		}
		params.push_back(type);
		paramRefs.push_back(param.isRef);
	}
	const Type* returnType = ResolveType(function.returnType, function.line, function.column, true);
	if (IsError(returnType)) ok = false;
	if (!ok) return;

	const Type* sameName = mTypes.Find(function.name);
        if (sameName && (sameName->IsUserType() || sameName->kind == TypeKind::Enum)) {
		Error(function.line, function.column,
			  "'" + function.name + "' is already the name of a type");
		return;
	}

	if (function.isNative) {
		if (function.name == "main" || function.name.rfind("operator", 0) == 0) {
			Error(function.line, function.column,
				  "'" + function.name + "' cannot be a native fn; it has to be written in Bytevite");
			return;
		}
		for (std::size_t i = 0; i < params.size(); i++) {
			if (!IsBorderType(params[i])) {
				Error(function.line, function.column,
					  "native fn '" + function.name + "': parameter '" + function.params[i].name + "' is "
                                          + params[i]->name + ", but only Int, Float, Bool, String, native Enum and native Struct can cross into C++");
				return;
			}
			if (paramRefs[i] && IsNativeEnumType(params[i])) {
				Error(function.line, function.column,
					  "native fn '" + function.name + "': parameter '" + function.params[i].name
					  + "' is a native Enum, which cannot be passed by reference; use a value parameter");
				return;
			}
		}
		if (returnType != mTypes.Void() && !IsBorderType(returnType)) {
			Error(function.line, function.column,
				  "native fn '" + function.name + "' returns " + returnType->name
                                  + ", but only Void, Int, Float, Bool, String, native Enum and native Struct can cross into C++");
			return;
		}
	}

	if (function.name.rfind("operator", 0) == 0) {
		if (!CheckOperatorDecl(function, params, returnType)) return;
	}

	if (function.name == "main") {
		for (const FunctionSymbol* other : mFunctions.FindByName("main")) {
			if (other->library.empty()) {
				Error(function.line, function.column,
					  "main cannot be overloaded (the first main is on line " + std::to_string(other->line) + ")");
				return;
			}
		}
		if (returnType != mTypes.Void() && returnType != mTypes.Int()) {
			Error(function.line, function.column, "main must return Void or Int");
			return;
		}
		if (!params.empty()) {
			Error(function.line, function.column, "main takes no parameters");
			return;
		}
	}

	FunctionSymbol symbol;
	symbol.name = function.name;
	symbol.params = params;
	symbol.paramRefs = paramRefs;
	symbol.returnType = returnType;
	symbol.decl = &function;
	symbol.isPrivate = function.isPrivate;
	symbol.line = function.line;
	symbol.column = function.column;

	FunctionSymbol* added = mFunctions.Add(symbol);
	if (!added) {
		const FunctionSymbol* first = mFunctions.FindExact("", function.name, params);
		std::string where = first ? " (first defined on line " + std::to_string(first->line) + ")" : "";
		Error(function.line, function.column,
			  "'" + SignatureOf(symbol) + "' is already defined" + where);
		return;
	}

WarnNarrowNative(function);

	if (function.isNative) {
		NativeFunction native;
		native.name = function.name;
		native.params = params;
		native.refs = paramRefs;
		native.returnType = returnType;
		native.cppCall = function.name;
		native.cppHeader = JoinCppHeaders();
		mNatives.Add(native);
		added->native = mNatives.FindExact("", function.name, params);
	}

	for (const FunctionSymbol* other : mFunctions.FindByName(function.name)) {
		if (other == added) continue;
		if (other->library.empty() || other->isMethod) continue;
		if (!mImported.contains(other->library)) continue;
		if (other->params != params) continue;

		std::string kind = other->native ? "a native function from " : "a function from ";
		std::string impl = other->native ? "native" : "library";
		Warning(function.line, function.column,
				"User-defined function " + SignatureOf(*added) + " shadows " + kind + other->library
				+ ". Consider using " + other->library + "." + function.name
				+ "() when you intend to call the " + impl + " implementation.");
	}
	function.symbol = added;
}

void SemanticAnalyzer::DeclareGeneric(FunctionStatement& function)
{
	if (function.name == "main") {
		Error(function.line, function.column, "main cannot have type parameters");
		return;
	}

	if (function.isNative && mCppHeaders.empty()) {
		Error(function.line, function.column,
			  "'native fn " + function.name + "' needs a C++ header to bind to; add import cpp \"header.h\"; at the top of the file");
		return;
	}

	const Type* sameName = mTypes.Find(function.name);
        if (sameName && (sameName->IsUserType() || sameName->kind == TypeKind::Enum)) {
		Error(function.line, function.column,
			  "'" + function.name + "' is already the name of a type");
		return;
	}

	TypeBindings probe;
	bool ok = true;
	for (const std::string& param : function.typeParams) {
		if (mTypes.Find(param)) {
			Error(function.line, function.column,
				  "type parameter '" + param + "' of '" + function.name
				  + "' is already the name of a type; pick another name, like T or U");
			ok = false;
		}
		probe[param] = "Int";
	}

	std::set<std::string> paramNames;
	for (const Parameter& param : function.params) {
		if (!paramNames.insert(param.name).second) {
			Error(function.line, function.column,
				  "parameter '" + param.name + "' is declared twice in '" + function.name + "'");
			ok = false;
		}
		if (probe.contains(param.name)) {
			Error(function.line, function.column,
				  "parameter '" + param.name + "' of '" + function.name + "' has the same name as a type parameter");
			ok = false;
		}
		if (param.isRef && function.isNative && !IsNativeSpelling(param.typeName, function.typeParams)) {
			Error(function.line, function.column,
				  "native fn '" + function.name + "': parameter '" + param.name + "' is " + param.typeName
				  + ", but a native template only takes its type parameters (like T), Int, Float, Bool and String");
			ok = false;
		}
		if (function.isNative && !IsNativeSpelling(param.typeName, function.typeParams)) {
			Error(function.line, function.column,
				  "native fn '" + function.name + "': parameter '" + param.name + "' is " + param.typeName
				  + ", but a native template only takes its type parameters (like T), Int, Float, Bool and String");
			ok = false;
			continue;
		}
		const Type* type = ResolveType(
			SubstituteType(param.typeName, probe),
			function.line,
			function.column,
			false
		);
		if (IsError(type)) ok = false;
	}

	const Type* returnType = ResolveType(
		SubstituteType(function.returnType, probe), function.line, function.column, true);
	if (IsError(returnType)) ok = false;

	if (function.isNative && function.returnType != "Void"
		&& !IsNativeSpelling(function.returnType, function.typeParams)) {
		Error(function.line, function.column,
			  "native fn '" + function.name + "' returns " + function.returnType
			  + ", but a native template can only return Void, its type parameters, Int, Float, Bool or String");
		ok = false;
	}
	if (!ok) return;

	if (!function.isNative) WarnUnusedTypeParams(function);
	this->mGenerics[function.name].push_back(&function);
}

bool SemanticAnalyzer::IsNativeSpelling(
	const std::string& name,
	const std::vector<std::string>& typeParams) const
{
	if (std::find(typeParams.begin(), typeParams.end(), name) != typeParams.end())
		return true;
	return name == "Int" || name == "Float" || name == "Bool" || name == "String";
}

void SemanticAnalyzer::WarnUnusedTypeParams(const FunctionStatement& function)
{
	for (const std::string& param : function.typeParams) {
		const std::vector<std::string> one = { param };
		bool inParams = false;
		for (const Parameter& p : function.params) {
			if (MentionsAny(p.typeName, one)) inParams = true;
		}
		const bool inReturn = MentionsAny(function.returnType, one);

		if (!inParams && !inReturn)
			Warning(function.line, function.column,
					"type parameter '" + param + "' of '" + function.name + "' is never used");
		else if (!inParams)
			Warning(function.line, function.column,
					"type parameter '" + param + "' of '" + function.name
					+ "' only appears in the return type, so every call has to choose it: "
					+ function.name + "<Type>(...)");
	}
}

bool SemanticAnalyzer::Unify(
	const std::string& pattern,
	const Type* actual,
	const std::vector<std::string>& typeParams,
	const std::set<std::string>& fixed,
	TypeBindings& bindings,
	std::map<std::string, std::size_t>& origin,
	std::size_t argIndex,
	std::string& why,
	bool nested)
{
	if (!MentionsAny(pattern, typeParams)) return true;

	if (pattern.size() > 2 && pattern.compare(pattern.size() - 2, 2, "[]") == 0) {
		if (actual->kind != TypeKind::Array) {
			why = "the parameter is " + pattern + ", which needs an array, but this is " + actual->name;
			return false;
		}
		return Unify(pattern.substr(0, pattern.size() - 2), actual->element, typeParams, fixed, bindings, origin, argIndex, why, true);
	}

	if (pattern.size() > 1 && pattern.back() == '?') {
		if (actual->kind == TypeKind::Null) return true;
		const Type* target = (actual->kind == TypeKind::Nullable) ? actual->element : actual;
		return Unify(pattern.substr(0, pattern.size() - 1), target, typeParams, fixed, bindings, origin, argIndex, why, nested);
	}

	if (actual->kind == TypeKind::Null || actual->kind == TypeKind::Error) return true;

	auto found = bindings.find(pattern);

	if (fixed.contains(pattern)) {
		const Type* given = mTypes.Find(found->second);
		bool accepted = !given || given == actual;
		if (!accepted && !nested) {
			const Type* inner = given->kind == TypeKind::Nullable ? given->GetUnderlying() : given;
			accepted = (given->kind == TypeKind::Nullable && actual == inner)
				|| (inner == mTypes.Float() && actual == mTypes.Int());
		}
		if (!accepted) {
			why = pattern + " was given as " + found->second + ", but this is " + actual->name;
			return false;
		}
		return true;
	}

	if (found == bindings.end()) {
		bindings[pattern] = actual->name;
		origin[pattern] = argIndex;
		return true;
	}
	if (found->second == actual->name) return true;
	if (found->second == "Int" && actual == mTypes.Float()) {
		found->second = "Float";
		return true;
	}
	if (found->second == "Float" && actual == mTypes.Int()) return true;

	why = pattern + " was already " + found->second + " (from argument "
		+ std::to_string(origin[pattern] + 1) + "), but this is " + actual->name;
	return false;
}

bool SemanticAnalyzer::Deduce(
	CallExpr& call,
	FunctionStatement& generic,
	const std::vector<const Type*>& argTypes,
	GenericCandidate& out,
	std::string& why)
{
	if (generic.params.size() != argTypes.size()) {
		why = "it takes " + Plural(generic.params.size(), "argument")
			+ ", but this call passes " + std::to_string(argTypes.size());
		return false;
	}
	if (call.typeArgs.size() > generic.typeParams.size()) {
		why = "it has " + Plural(generic.typeParams.size(), "type parameter")
			+ ", but " + std::to_string(call.typeArgs.size()) + " type arguments were written";
		return false;
	}

	auto hasVoid = [](const Type* type) {
		while (type->kind == TypeKind::Array || type->kind == TypeKind::Nullable)
			type = type->element;
		return type->kind == TypeKind::Void;
	};

	TypeBindings bindings;
	std::set<std::string> fixed;
	std::map<std::string, std::size_t> origin;
	for (size_t i = 0; i < call.typeArgs.size(); ++i) {
		const Type* given = mTypes.Find(call.typeArgs[i]);
		if (!given) {
			why = UnknownTypeText(call.typeArgs[i]);
			return false;
		}
		if (hasVoid(given)) {
			why = "Void cannot be a type argument";
			return false;
		}
		bindings[generic.typeParams[i]] = given->name;
		fixed.insert(generic.typeParams[i]);
	}

	for (std::size_t i = 0; i < argTypes.size(); i++) {
		std::string reason;
		if (!Unify(generic.params[i].typeName, argTypes[i], generic.typeParams, fixed, bindings, origin, i, reason)) {
			why = "argument " + std::to_string(i + 1) + " ('" + generic.params[i].name + "'): " + reason;
			return false;
		}
	}

	for (const std::string& param : generic.typeParams) {
		if (bindings.contains(param)) continue;

		const std::vector<std::string> one = { param };
		bool inParams = false;
		for (const Parameter& p : generic.params) {
			if (MentionsAny(p.typeName, one)) inParams = true;
		}

		if (inParams)
			why = "cannot infer '" + param + "' from these arguments; write "
			+ generic.name + "<...>(...) to choose the types yourself";
		else
			why = "'" + param + "' is not used by any parameter, so it cannot be inferred; write "
			+ generic.name + "<...>(...) to choose the types yourself";
		return false;
	}

	if (generic.isNative) {
		for (const std::string& param : generic.typeParams) {
			const Type* bound = mTypes.Find(bindings[param]);
			if (!bound || !IsBorderType(bound)) {
				why = param + " is " + bindings[param]
					+ ", but a native template only works with Int, Float, Bool and String";
				return false;
			}
		}
	}

	std::vector<const Type*> params;
	for (const Parameter& param : generic.params) {
		const std::string concrete = SubstituteType(param.typeName, bindings);
		const Type* type = mTypes.Find(concrete);
		if (!type || hasVoid(type)) {
			why = "with " + DescribeBindings(generic.typeParams, bindings) + " the parameter '" + param.name
				+ "' would be '" + concrete + "', which is not a usable type";
			return false;
		}
		params.push_back(type);
	}

	const std::string returnName = SubstituteType(generic.returnType, bindings);
	const Type* returnType = mTypes.Find(returnName);
	if (!returnType || (returnType->kind != TypeKind::Void && hasVoid(returnType))) {
		why = "with " + DescribeBindings(generic.typeParams, bindings) + " the return type would be '"
			+ returnName + "', which is not a usable type";
		return false;
	}

	std::string instanceName = generic.name + "<";
	for (std::size_t i = 0; i < generic.typeParams.size(); i++) {
		if (i > 0) instanceName += ",";
		instanceName += bindings[generic.typeParams[i]];
	}
	instanceName += ">";

	out.symbol.name = instanceName;
	out.symbol.params = params;
	for (const Parameter& param : generic.params)
		out.symbol.paramRefs.push_back(param.isRef);
	out.symbol.returnType = returnType;
	out.symbol.isPrivate = generic.isPrivate;
	out.symbol.isGenericInstance = true;
	out.symbol.line = generic.line;
	out.symbol.column = generic.column;
	out.generic = &generic;
	out.bindings = bindings;
	return true;
}

const FunctionSymbol* SemanticAnalyzer::Realize(GenericCandidate& candidate, int line, int column)
{
	const FunctionSymbol* existing = mFunctions.FindExact(
		"", candidate.symbol.name, candidate.symbol.params);
	if (existing) return existing;

	if (mInstanceCount >= MAX_GENERIC_INSTANCES) {
		Error(line, column,
			  "too many generic instances (over " + std::to_string(MAX_GENERIC_INSTANCES)
			  + "); '" + candidate.generic->name + "' probably keeps instantiating itself with bigger types");
		return nullptr;
	}
	mInstanceCount++;

	if (candidate.generic->isNative)
		return RealizeNative(candidate);

	StatementPointer cloned = candidate.generic->Clone(candidate.bindings);
	auto* function = static_cast<FunctionStatement*>(cloned.get());
	function->name = candidate.symbol.name;

	FunctionSymbol symbol = candidate.symbol;
	symbol.decl = function;

	FunctionSymbol* added = mFunctions.Add(symbol);
	if (!added) return nullptr;
	function->symbol = added;

	mPending.push_back({
		std::move(cloned),
		line,
		column,
		DescribeBindings(candidate.generic->typeParams, candidate.bindings),
		candidate.generic->file,
		mFile
					   });
	return added;
}

const FunctionSymbol* SemanticAnalyzer::RealizeNative(GenericCandidate& candidate)
{
	const FunctionStatement& generic = *candidate.generic;

	NativeFunction native;
	native.name = generic.name + "__T";
	for (const std::string& param : generic.typeParams)
		native.name += "_" + candidate.bindings.at(param);
	native.params = candidate.symbol.params;
	native.refs = candidate.symbol.paramRefs;
	native.returnType = candidate.symbol.returnType;
	native.cppCall = generic.name;
	native.cppHeader = JoinCppHeaders();
	for (const std::string& param : generic.typeParams)
		native.cppTemplateArgs.push_back(mTypes.Find(candidate.bindings.at(param)));

	mNatives.Add(native);

	FunctionSymbol symbol = candidate.symbol;
	symbol.native = mNatives.FindExact("", native.name, native.params);

	FunctionSymbol* added = mFunctions.Add(symbol);
	if (!added) return nullptr;
	added->mangled = MangleName(native.name, native.params);
	return added;
}

void SemanticAnalyzer::DrainInstances(std::vector<StatementPointer>& program)
{
	while (!mPending.empty()) {
		std::vector<PendingInstance> batch = std::move(mPending);
		mPending.clear();

		for (PendingInstance& pending : batch) {
			auto* function = static_cast<FunctionStatement*>(pending.function.get());
			function->file = pending.file;
			EnterFile(*function);
			std::string from = "";
			if (!pending.callerFile.empty() && pending.callerFile != mFile)
				from = " of " + std::filesystem::path(pending.callerFile).filename().string();
			mInstanceNote = " (in '" + function->name + "' with " + pending.where
				+ ", called on line " + std::to_string(pending.line) + from + ")";
			CheckFunctionBody(*function);
			mInstanceNote.clear();
			program.push_back(std::move(pending.function));
		}
	}
}

std::string SemanticAnalyzer::GenericSignature(const FunctionStatement& generic) const
{
	std::string text = generic.name + "<";
	for (std::size_t i = 0; i < generic.typeParams.size(); i++) {
		if (i > 0) text += ", ";
		text += generic.typeParams[i];
	}
	text += ">(";
	for (std::size_t i = 0; i < generic.params.size(); i++) {
		if (i > 0) text += ", ";
		text += generic.params[i].typeName;
	}
	return text + ")";
}

bool SemanticAnalyzer::IsNativeStructType(const Type* type) const
{
        return type->kind == TypeKind::Struct && type->isNative;
}

bool SemanticAnalyzer::IsNativeEnumType(const Type* type) const
{
        return type->kind == TypeKind::Enum && type->isNative;
}

bool SemanticAnalyzer::CanPassByRef(const Type* type) const
{
	return type->kind == TypeKind::Int || type->kind == TypeKind::Float
		|| type->kind == TypeKind::Bool || type->kind == TypeKind::String
		|| type->kind == TypeKind::Enum || type->IsUserType()
		|| type->kind == TypeKind::Array || type->kind == TypeKind::Nullable
		|| type->kind == TypeKind::Struct;
}

bool SemanticAnalyzer::IsBorderType(const Type* type) const
{
	return type == mTypes.Int() || type == mTypes.Float()
                || type == mTypes.Bool() || type == mTypes.String()
                || IsNativeEnumType(type) || IsNativeStructType(type);
}

bool SemanticAnalyzer::IsNativeStructField(const Type* type) const
{
        return type == mTypes.Int() || type == mTypes.Float()
                || type == mTypes.String() || IsNativeEnumType(type);
}


void SemanticAnalyzer::WarnNarrowNative(const FunctionStatement& function)
{
	if (!function.isNative || mCppHeaders.empty())
		return;

	static std::set<std::string> warned;
	for (const std::string& header : mCppHeaders) {
		if (header.size() < 3 || header.front() != '"' || header.back() != '"')
			continue;
		const std::string file = header.substr(1, header.size() - 2);
		std::ifstream in(file);
		if (!in)
			continue;
		const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		const std::string key = " " + function.name + "(";
		std::size_t at = text.find(key);
		while (at != std::string::npos) {
			std::size_t open = at + key.size() - 1;
			std::size_t close = open;
			int depth = 1;
			while (close + 1 < text.size() && depth > 0) {
				close++;
				if (text[close] == '(') depth++;
				if (text[close] == ')') depth--;
			}
			const std::string params = text.substr(open + 1, close - open - 1);
			std::size_t declStart = 0;
			for (std::size_t i = at; i-- > 0;) {
				const char c = text[i];
				if (c == ';' || c == '{' || c == '}' || c == '\n') {
					declStart = i + 1;
					break;
				}
			}
			const std::string ret = text.substr(declStart, at - declStart);
			const std::vector<std::string> narrow = { "int", "float", "unsigned", "short", "char" };
			for (const std::string& word : narrow) {
				std::size_t p = 0;
				while ((p = params.find(word, p)) != std::string::npos) {
					const char before = p == 0 ? '(' : params[p - 1];
					const std::size_t after = p + word.size();
					const char next = after < params.size() ? params[after] : ',';
					const bool delimited = (before == ' ' || before == '(' || before == ',' || before == '*')
						&& (next == ' ' || next == ',' || next == ')' || next == '*');
					if (delimited && warned.insert(function.name + "@" + word + "@" + file).second) {
						if (word == "int")
							Warning(function.line, function.column,
								"native fn '" + function.name + "': the C++ header uses 'int' (32-bit); Bytevite Int is 64-bit - use 'long long'");
						else if (word == "float")
							Warning(function.line, function.column,
								"native fn '" + function.name + "': the C++ header uses 'float' (32-bit); Bytevite Float is 64-bit - use 'double'");
						else
							Warning(function.line, function.column,
								"native fn '" + function.name + "': the C++ header uses '" + word + "'; use long long / double / bool / std::string at the border");
					}
					p += word.size();
				}
				p = 0;
				while ((p = ret.find(word, p)) != std::string::npos) {
					const bool retDelimited =
						(p == 0 || ret[p - 1] == ' ' || ret[p - 1] == '\t' || ret[p - 1] == '*' || ret[p - 1] == '\n')
						&& (p + word.size() == ret.size() || ret[p + word.size()] == ' ' || ret[p + word.size()] == '\t'
							|| ret[p + word.size()] == '\n' || ret[p + word.size()] == '*');
					if (retDelimited && warned.insert(function.name + "@" + word + "@ret@" + file).second) {
						if (word == "int")
							Warning(function.line, function.column,
								"native fn '" + function.name + "': the C++ header returns 'int' (32-bit); Bytevite Int is 64-bit - use 'long long'");
						else if (word == "float")
							Warning(function.line, function.column,
								"native fn '" + function.name + "': the C++ header returns 'float' (32-bit); Bytevite Float is 64-bit - use 'double'");
						else
							Warning(function.line, function.column,
								"native fn '" + function.name + "': the C++ header returns '" + word + "'; use long long / double / bool / std::string at the border");
					}
					p += word.size();
				}
			}
			at = text.find(key, close);
		}
	}
}

std::string SemanticAnalyzer::JoinCppHeaders() const
{
	std::string joined;
	for (const std::string& header : mCppHeaders) {
		if (!joined.empty()) joined += ";";
		joined += header;
	}
	return joined;
}

void SemanticAnalyzer::DeclareMethod(FunctionStatement& function, const Type* type)
{
	std::vector<const Type*> params;
	std::vector<bool> paramRefs;
	params.push_back(type);
	paramRefs.push_back(false);

	std::set<std::string> paramNames;
	bool ok = true;

	for (const Parameter& param : function.params) {
		const Type* t = ResolveType(param.typeName, function.line, function.column, false);
		if (IsError(t)) ok = false;
		if (!paramNames.insert(param.name).second) {
			Error(function.line, function.column,
				  "parameter '" + param.name + "' is declared twice in '" + function.name + "'");
			ok = false;
		}
		if (param.isRef && !IsError(t) && !CanPassByRef(t)) {
			Error(function.line, function.column,
				  "parameter '" + param.name + "' of '" + function.name + "' cannot be passed by reference: "
				  + t->name + " is a value that a reference cannot alias");
			ok = false;
		}
		params.push_back(t);
		paramRefs.push_back(param.isRef);
	}
	const Type* returnType = ResolveType(function.returnType, function.line, function.column, true);
	if (IsError(returnType)) ok = false;
	if (!ok) return;

	if (function.name == "init" && returnType != mTypes.Void()) {
		Error(function.line, function.column,
			  "fn init must return Void; a constructor builds the object, it does not return a value");
		return;
	}

	FunctionSymbol symbol;
	symbol.name = function.name;
	symbol.params = params;
	symbol.paramRefs = paramRefs;
	symbol.returnType = returnType;
	symbol.decl = &function;
	symbol.isMethod = true;
	symbol.isPrivate = function.isPrivate;
	symbol.owner = type;
	symbol.line = function.line;
	symbol.column = function.column;

	FunctionSymbol* added = mFunctions.Add(symbol);
	if (!added) {
		Error(function.line, function.column,
			  "'" + SignatureOf(symbol) + "' is already defined");
		return;
	}
	function.symbol = added;
}

bool SemanticAnalyzer::CheckOperatorDecl(
	FunctionStatement& function,
	const std::vector<const Type*>& params,
	const Type* returnType)
{
	const std::string op = function.name.substr(8);

	const bool unaryMinus = (op == "-" && params.size() == 1);
	const std::size_t wanted = unaryMinus ? 1 : 2;
	if (params.size() != wanted) {
		Error(function.line, function.column,
			  "operator" + op + " takes " + std::to_string(wanted) + " parameter(s)");
		return false;
	}

	bool hasUserType = false;
	for (const Type* param : params)
		if (param->IsUserType()) hasUserType = true;

	if (!hasUserType) {
		Error(function.line, function.column,
			  "at least one parameter of operator" + op + " must be a Struct or Class (Int + Int can't be redefined)");
		return false;
	}

	const bool mustBeBool = (op == "==" || op == "===" || op == "<" || op == ">" || op == "<=" || op == ">=");
	if (mustBeBool && returnType != mTypes.Bool()) {
		Error(function.line, function.column, "operator" + op + " must return Bool");
		return false;
	}
	if (op == ":=" && returnType == mTypes.Void()) {
		Error(function.line, function.column, "operator:= must return the value to store, not Void");
		return false;
	}
	if (op == ":=" || op == "===") {
		for (const auto& param : function.params) {
			if (!param.isRef) continue;
			Error(function.line, function.column, "operator" + op + " can't take 'ref' parameters");
			return false;
		}
	}
	return true;
}

void SemanticAnalyzer::DeclareGlobals(std::vector<StatementPointer>& program)
{
	for (auto& statement : program) {
		auto* decl = dynamic_cast<VarDeclStatement*>(statement.get());
		if (!decl) continue;

		EnterFile(*decl);
		CheckVarDecl(*decl, SymbolKind::Global);
	}
}

void SemanticAnalyzer::CheckBodies(std::vector<StatementPointer>& program)
{
	for (auto& statement : program) {
		EnterFile(*statement);
		auto* function = dynamic_cast<FunctionStatement*>(statement.get());
		if (function) {
			if (!function->typeParams.empty()) continue;
			CheckFunctionBody(*function);
			continue;
		}

		auto* typeDecl = dynamic_cast<TypeDeclStatement*>(statement.get());
		if (typeDecl) {
			for (auto& entry : mDeclaredTypes) {
				if (entry.first == typeDecl) {
					CheckTypeBodies(*typeDecl, entry.second);
					break;
				}
			}
			continue;
		}

		if (dynamic_cast<VarDeclStatement*>(statement.get()))
			continue;

		CheckStatement(*statement);
	}

	DrainInstances(program);
}

void SemanticAnalyzer::CheckFunctionBody(FunctionStatement& function, const Type* owner)
{
	if (function.isNative) return;
	if (!function.body) return;

	const Type* savedReturn = mCurrentReturnType;
	const bool savedInFn = mInFunction;
	const Type* savedType = mCurrentType;
	auto savedAssigned = mAssigned;
	bool savedReachable = mReachable;
	const bool savedInvariant = mInInvariant;
	const bool savedEnsure = mHasEnsure;
	const Statement* savedFinal = mFinalReturn;

	mInInvariant = owner && function.name == "invariant";
	PlaceContracts(function);

	mCurrentReturnType = function.symbol ? function.symbol->returnType : nullptr;
	mInFunction = true;
	mAssigned.clear();
	mReachable = true;

	PushScope();

	if (owner) {
		Symbol selfSym{ SymbolKind::Parameter, "self", owner, true, function.line, function.column, mNextSymbolId++ };
		Current().Declare(selfSym);
		function.selfId = selfSym.id;
		mAssigned.insert(selfSym.id);
	}

	for (Parameter& param : function.params) {
		const Type* type = ResolveType(param.typeName, function.line, function.column, false);
		Symbol symbol{ SymbolKind::Parameter, param.name, type, true, function.line, function.column, mNextSymbolId++ };
		symbol.isRef = param.isRef;
		Current().Declare(symbol);
		param.symbolId = symbol.id;
		mAssigned.insert(symbol.id);
	}

	if (function.body)
		CheckStatement(*function.body);

	PopScope();

	mCurrentReturnType = savedReturn;
	mInFunction = savedInFn;
	mCurrentType = savedType;
	mAssigned = savedAssigned;
	mReachable = savedReachable;
	mInInvariant = savedInvariant;
	mHasEnsure = savedEnsure;
	mFinalReturn = savedFinal;
}

void SemanticAnalyzer::PlaceContracts(FunctionStatement& function)
{
	mHasEnsure = false;
	mFinalReturn = nullptr;

	auto* body = dynamic_cast<BlockStatement*>(function.body.get());
	if (!body) return;

	auto& list = body->statements;
	std::size_t first = 0;
	std::size_t last = list.size();

	while (first < last) {
		auto* check = dynamic_cast<IfStatement*>(list[first].get());
		if (!check || check->contract != "requires") break;
		check->placed = true;
		first++;
	}

	if (last > first && dynamic_cast<ReturnStatement*>(list[last - 1].get())) {
		mFinalReturn = list[last - 1].get();
		last--;
	}

	while (last > first) {
		auto* check = dynamic_cast<IfStatement*>(list[last - 1].get());
		if (!check || check->contract != "ensure") break;
		check->placed = true;
		mHasEnsure = true;
		last--;
	}
}

void SemanticAnalyzer::CheckContract(IfStatement& stmt)
{
	if (!stmt.placed) {
		Error(stmt.line, stmt.column, stmt.contract == "requires"
			  ? "'requires' can only be at the start of a function body"
			  : "'ensure' can only be at the end of a function body, before the final return");
	}
	mContractDepth++;
	CheckIf(stmt);
	mContractDepth--;
}

void SemanticAnalyzer::CheckTypeBodies(TypeDeclStatement& decl, const Type* type)
{
	const Type* savedType = mCurrentType;
	mCurrentType = type;

	for (auto& method : decl.methods) {
		auto* function = dynamic_cast<FunctionStatement*>(method.get());
		if (function)
			CheckFunctionBody(*function, type);
		else
			CheckStatement(*method);
	}

	mCurrentType = savedType;
}

void SemanticAnalyzer::CheckStatement(Statement& stmt)
{
	if (auto* block = dynamic_cast<BlockStatement*>(&stmt)) {
		CheckBlock(*block);
		return;
	}
	if (auto* expr = dynamic_cast<ExprStatement*>(&stmt)) {
		if (expr->expr) CheckExpr(expr->expr);
		return;
	}
	if (auto* var = dynamic_cast<VarDeclStatement*>(&stmt)) {
		CheckVarDecl(*var, SymbolKind::Variable);
		return;
	}
	if (auto* assign = dynamic_cast<AssignStatement*>(&stmt)) {
		CheckAssign(*assign);
		return;
	}
	if (auto* ifStmt = dynamic_cast<IfStatement*>(&stmt)) {
		if (ifStmt->contract.empty())
			CheckIf(*ifStmt);
		else
			CheckContract(*ifStmt);
		return;
	}
	if (auto* whileStmt = dynamic_cast<WhileStatement*>(&stmt)) {
		CheckWhile(*whileStmt);
		return;
	}
	if (auto* forStmt = dynamic_cast<ForStatement*>(&stmt)) {
		CheckFor(*forStmt);
		return;
	}
	if (auto* range = dynamic_cast<ForRange*>(&stmt)) {
		CheckForRange(*range);
		return;
	}
	if (auto* ret = dynamic_cast<ReturnStatement*>(&stmt)) {
		CheckReturn(*ret);
		return;
	}
        if (auto* tryStmt = dynamic_cast<TryStatement*>(&stmt)) {
                CheckTry(*tryStmt);
                return;
        }
        if (auto* throwStmt = dynamic_cast<ThrowStatement*>(&stmt)) {
                CheckThrow(*throwStmt);
                return;
        }
	if (dynamic_cast<BreakStatement*>(&stmt)) {
		if (mLoopDepth <= 0)
			Error(stmt.line, stmt.column, "'break' is only allowed inside a loop");
		mReachable = false;
		return;
	}
	if (dynamic_cast<ContinueStatement*>(&stmt)) {
		if (mLoopDepth <= 0)
			Error(stmt.line, stmt.column, "'continue' is only allowed inside a loop");
		mReachable = false;
		return;
	}
}

void SemanticAnalyzer::CheckBlock(BlockStatement& block)
{
	PushScope();
	auto savedNarrowed = mNarrowed;
	for (std::size_t i = 0; i < block.statements.size(); i++) {
		if (!mReachable) {
			block.statements.erase(block.statements.begin() + i, block.statements.end());
			break;
		}
		CheckStatement(*block.statements[i]);
	}
	mNarrowed = Surviving(savedNarrowed);
	PopScope();
}

bool SemanticAnalyzer::IsPlaceExpr(Expression& expr) const
{
	return dynamic_cast<IdentExpr*>(&expr) != nullptr
		|| dynamic_cast<MemberExpr*>(&expr) != nullptr
		|| dynamic_cast<IndexExpr*>(&expr) != nullptr;
}

void SemanticAnalyzer::CheckAssign(AssignStatement& assign)
{
	if (assign.op == ":=") {
		CheckPointAssign(assign);
		return;
	}
	mInAssignTarget = assign.op == "=" && dynamic_cast<IdentExpr*>(assign.target.get()) != nullptr;
	const Type* placeType = CheckExpr(assign.target);
	mInAssignTarget = false;
	if (IsError(placeType)) {
		if (assign.value) CheckExpr(assign.value);
		return;
	}

	bool mutablePlace = true;
	if (auto* ident = dynamic_cast<IdentExpr*>(assign.target.get())) {
		const Symbol* symbol = Current().Lookup(ident->name);
		if (symbol) {
			ident->symbolId = symbol->id;
			ident->isGlobal = (symbol->kind == SymbolKind::Global);
			mutablePlace = symbol->isMutable;
			mAssigned.insert(symbol->id);
			mNarrowed.erase(symbol->id);
		}
	}
	else if (auto* member = dynamic_cast<MemberExpr*>(assign.target.get())) {
		const Type* objType = member->object ? member->object->type : nullptr;
		if (objType && objType->kind == TypeKind::Array && member->fieldIndex == -2) {
			Error(assign.line, assign.column,
				  "cannot assign to 'length'; it is read-only (use resize(n) to change the size)");
			return;
		}
		if (objType == mTypes.String() && member->fieldIndex == -2) {
			Error(assign.line, assign.column, "cannot assign to 'length'; a String can't be changed");
			return;
		}
		if (objType && objType->IsUserType()
			&& member->fieldIndex >= 0
			&& member->fieldIndex < static_cast<int>(objType->fields.size()))
		{
			mutablePlace = objType->fields[member->fieldIndex].isMutable;
		}
	}

	if (auto* index = dynamic_cast<IndexExpr*>(assign.target.get())) {
		if (index->object && index->object->type == mTypes.String()) {
			Error(assign.line, assign.column,
				  "a String can't be changed; build a new one with substring or replace");
			return;
		}
	}

	const Expression* walk = assign.target.get();
	bool throughField = false;
	while (walk) {
		if (auto* m = dynamic_cast<const MemberExpr*>(walk)) {
			throughField = true;
			walk = m->object.get();
		}
		else if (auto* i = dynamic_cast<const IndexExpr*>(walk))
			walk = i->object.get();
		else if (auto* c = dynamic_cast<const CastExpr*>(walk))
			walk = c->expr.get();
		else break;
	}
	auto* rootIdent = dynamic_cast<const IdentExpr*>(walk);
	if (throughField && rootIdent && rootIdent->symbolId >= 0) {
		const Symbol* owner = Current().Lookup(rootIdent->name);
		const Type* ownerType = owner ? owner->type : nullptr;
		if (ownerType && ownerType->kind == TypeKind::Nullable) ownerType = ownerType->GetUnderlying();
		if (owner && !owner->isMutable && ownerType && ownerType->IsUserType()) {
			Error(assign.line, assign.column,
				  "cannot change a field of '" + owner->name + "' from outside; it was declared with 'let' (change it through a method instead)");
			if (assign.value) CheckExpr(assign.value);
			return;
		}
	}

	const Expression* holder = nullptr;
	if (auto* index = dynamic_cast<IndexExpr*>(assign.target.get()))
		holder = index->object.get();
	else if (auto* member = dynamic_cast<MemberExpr*>(assign.target.get()))
		holder = member->object.get();

	std::string frozen = FrozenArray(holder);
	if (!frozen.empty()) {
		Error(assign.line, assign.column,
			  "cannot change the array '" + frozen + "'; it was declared with 'let'");
		if (assign.value) CheckExpr(assign.value);
		return;
	}

	if (assign.op == "++" || assign.op == "--") {
		if (placeType != mTypes.Int()) {
			Error(assign.line, assign.column,
				  "'" + assign.op + "' only works on Int, but this is " + placeType->name);
			return;
		}
		if (!mutablePlace)
			Error(assign.line, assign.column,
				  "cannot assign to an immutable value with '" + assign.op + "'");
		return;
	}

	if (assign.op == "=") {
		if (!assign.value) {
			Error(assign.line, assign.column, "missing value after '='");
			return;
		}
		if (!mutablePlace) {
			Error(assign.line, assign.column,
				  "cannot assign to an immutable value; it was declared with 'let'");
			CheckExpr(assign.value);
			return;
		}
		const Type* valueType = CheckExpr(assign.value, placeType);
		if (IsError(valueType)) return;
		if (valueType == mTypes.Void()) {
			Error(assign.value->line, assign.value->column, "a Void value can't be assigned");
			return;
		}
		if (!Coerce(assign.value, placeType)) {
			Error(assign.value->line, assign.value->column,
				  "cannot assign a " + valueType->name + " to a " + placeType->name
				  + " variable" + ConversionHint(valueType, placeType));
		}
		return;
	}

	const std::string opChar = assign.op.substr(0, 1);
	if (!mutablePlace) {
		Error(assign.line, assign.column,
			  "cannot assign to an immutable value with '" + assign.op + "'");
		if (assign.value) CheckExpr(assign.value);
		return;
	}
	if (!assign.value) {
		Error(assign.line, assign.column, "'" + assign.op + "' needs a value");
		return;
	}

	const Type* valueType = CheckExpr(assign.value);
	if (IsError(valueType)) return;
	if (valueType == mTypes.Void()) {
		Error(assign.value->line, assign.value->column, "a Void value can't be used in '" + assign.op + "'");
		return;
	}

	const Type* result = BinaryResult(opChar, placeType, valueType);
	const FunctionSymbol* userOp = nullptr;
	if (!result && (placeType->IsUserType() || valueType->IsUserType())) {
		userOp = FindOperator("operator" + opChar, { placeType, valueType });
		if (userOp) {
			result = userOp->returnType;
			Coerce(assign.value, userOp->params[1]);
			assign.userOperator = userOp;
		}
	}
	if (!result) {
		Error(assign.line, assign.column,
			  "operator '" + assign.op + "' cannot be applied to "
			  + placeType->name + " and " + valueType->name);
		return;
	}

	if (result != placeType) {
		Error(assign.line, assign.column,
			  "the result of '" + assign.op + "' is " + result->name
			  + ", but the target is " + placeType->name
			  + "; that would silently lose information");
		return;
	}

	if (!userOp && placeType == mTypes.Float() && valueType == mTypes.Int())
		Widen(assign.value);
}

void SemanticAnalyzer::CollectNullChecks(
	const Expression& cond,
	std::vector<int>& whenTrue,
	std::vector<int>& whenFalse
)
{
	if (auto* unary = dynamic_cast<const UnaryExpr*>(&cond)) {
		if (unary->op == "not" && unary->operand)
			CollectNullChecks(*unary->operand, whenFalse, whenTrue);
		return;
	}

	auto* binary = dynamic_cast<const BinaryExpr*>(&cond);
	if (!binary || !binary->left || !binary->right) return;

	if (binary->op == "and" || binary->op == "or") {
		std::vector<int> leftTrue, leftFalse, rightTrue, rightFalse;
		CollectNullChecks(*binary->left, leftTrue, leftFalse);
		CollectNullChecks(*binary->right, rightTrue, rightFalse);

		if (binary->op == "and") {
			whenTrue.insert(whenTrue.end(), leftTrue.begin(), leftTrue.end());
			whenTrue.insert(whenTrue.end(), rightTrue.begin(), rightTrue.end());
		}
		else {
			whenFalse.insert(whenFalse.end(), leftFalse.begin(), leftFalse.end());
			whenFalse.insert(whenFalse.end(), rightFalse.begin(), rightFalse.end());
		}
		return;
	}

	if (binary->op != "==" && binary->op != "!=") return;

	const IdentExpr* ident = dynamic_cast<const IdentExpr*>(binary->left.get());
	const Expression* other = binary->right.get();
	if (!ident) {
		ident = dynamic_cast<const IdentExpr*>(binary->right.get());
		other = binary->left.get();
	}
	if (!ident || !dynamic_cast<const NullExpr*>(other)) return;
	if (ident->symbolId < 0 || ident->isGlobal || !ident->type) return;
	if (ident->type->kind != TypeKind::Nullable) return;

	if (binary->op == "!=")
		whenTrue.push_back(ident->symbolId);
	else
		whenFalse.push_back(ident->symbolId);
}

void SemanticAnalyzer::CollectWrites(const Statement* stmt, std::set<std::string>& out) const
{
	if (!stmt) return;

	if (auto* s = dynamic_cast<const BlockStatement*>(stmt)) {
		for (const auto& inner : s->statements) CollectWrites(inner.get(), out);
	}
	else if (auto* s = dynamic_cast<const ExprStatement*>(stmt)) {
		CollectWrites(s->expr.get(), out);
	}
	else if (auto* s = dynamic_cast<const VarDeclStatement*>(stmt)) {
		if (auto* ident = dynamic_cast<const IdentExpr*>(s->init.get()); ident && s->isRef)
			out.insert(ident->name);
		CollectWrites(s->init.get(), out);
	}
	else if (auto* s = dynamic_cast<const AssignStatement*>(stmt)) {
		if (auto* ident = dynamic_cast<const IdentExpr*>(s->target.get()))
			out.insert(ident->name);
		if (auto* ident = dynamic_cast<const IdentExpr*>(s->value.get()); ident && s->op == ":=")
			out.insert(ident->name);
		CollectWrites(s->target.get(), out);
		CollectWrites(s->value.get(), out);
	}
	else if (auto* s = dynamic_cast<const IfStatement*>(stmt)) {
		CollectWrites(s->condition.get(), out);
		CollectWrites(s->thenBranch.get(), out);
		CollectWrites(s->elseBranch.get(), out);
	}
	else if (auto* s = dynamic_cast<const WhileStatement*>(stmt)) {
		CollectWrites(s->condition.get(), out);
		CollectWrites(s->body.get(), out);
	}
	else if (auto* s = dynamic_cast<const ForStatement*>(stmt)) {
		CollectWrites(s->init.get(), out);
		CollectWrites(s->condition.get(), out);
		CollectWrites(s->step.get(), out);
		CollectWrites(s->body.get(), out);
	}
	else if (auto* s = dynamic_cast<const ForRange*>(stmt)) {
		CollectWrites(s->start.get(), out);
		CollectWrites(s->end.get(), out);
		CollectWrites(s->body.get(), out);
	}
	else if (auto* s = dynamic_cast<const ReturnStatement*>(stmt)) {
		CollectWrites(s->value.get(), out);
	}
	else if (auto* s = dynamic_cast<const ThrowStatement*>(stmt)) {
		CollectWrites(s->value.get(), out);
	}
	else if (auto* s = dynamic_cast<const TryStatement*>(stmt)) {
		CollectWrites(s->tryBody.get(), out);
		for (const CatchClause& clause : s->catches) CollectWrites(clause.body.get(), out);
		CollectWrites(s->finallyBody.get(), out);
	}
}

void SemanticAnalyzer::CollectWrites(const Expression* expr, std::set<std::string>& out) const
{
	if (!expr) return;

	if (auto* e = dynamic_cast<const UnaryExpr*>(expr)) {
		CollectWrites(e->operand.get(), out);
	}
	else if (auto* e = dynamic_cast<const BinaryExpr*>(expr)) {
		CollectWrites(e->left.get(), out);
		CollectWrites(e->right.get(), out);
	}
	else if (auto* e = dynamic_cast<const TernaryExpr*>(expr)) {
		CollectWrites(e->condition.get(), out);
		CollectWrites(e->then_expr.get(), out);
		CollectWrites(e->else_expr.get(), out);
	}
	else if (auto* e = dynamic_cast<const NullCoalesceExpr*>(expr)) {
		CollectWrites(e->left.get(), out);
		CollectWrites(e->right.get(), out);
	}
	else if (auto* e = dynamic_cast<const NullAwareMemberExpr*>(expr)) {
		CollectWrites(e->object.get(), out);
	}
	else if (auto* e = dynamic_cast<const MemberExpr*>(expr)) {
		CollectWrites(e->object.get(), out);
	}
	else if (auto* e = dynamic_cast<const IndexExpr*>(expr)) {
		CollectWrites(e->object.get(), out);
		CollectWrites(e->index.get(), out);
	}
	else if (auto* e = dynamic_cast<const CastExpr*>(expr)) {
		CollectWrites(e->expr.get(), out);
	}
	else if (auto* e = dynamic_cast<const ArrayExpr*>(expr)) {
		for (const auto& item : e->elements) CollectWrites(item.get(), out);
	}
	else if (auto* e = dynamic_cast<const StructLiteralExpr*>(expr)) {
		for (const auto& field : e->fields) CollectWrites(field.value.get(), out);
	}
	else if (auto* e = dynamic_cast<const InterpolatedExpr*>(expr)) {
		for (const auto& item : e->exprs) CollectWrites(item.get(), out);
	}
	else if (auto* call = dynamic_cast<const CallExpr*>(expr)) {
		CollectWrites(call->callee.get(), out);

		std::string name;
		if (auto* ident = dynamic_cast<const IdentExpr*>(call->callee.get())) name = ident->name;
		else if (auto* member = dynamic_cast<const MemberExpr*>(call->callee.get())) name = member->name;

		for (std::size_t i = 0; i < call->args.size(); i++) {
			CollectWrites(call->args[i].get(), out);
			auto* ident = dynamic_cast<const IdentExpr*>(call->args[i].get());
			if (!ident) continue;

			bool byRef = false;
			for (const FunctionSymbol* fn : mFunctions.FindByName(name)) {
				const std::size_t at = i + (fn->isMethod ? 1 : 0);
				if (at < fn->paramRefs.size() && fn->paramRefs[at]) byRef = true;
			}
			if (auto generic = mGenerics.find(name); generic != mGenerics.end()) {
				for (const FunctionStatement* fn : generic->second)
					if (i < fn->params.size() && fn->params[i].isRef) byRef = true;
			}
			if (byRef) out.insert(ident->name);
		}
	}
}

void SemanticAnalyzer::DropNarrowing(const std::set<std::string>& names)
{
	for (const std::string& name : names) {
		if (const Symbol* symbol = Current().Lookup(name))
			mNarrowed.erase(symbol->id);
	}
}

std::set<int> SemanticAnalyzer::Surviving(const std::set<int>& before) const
{
	std::set<int> kept;
	for (int id : before) {
		if (mNarrowed.count(id)) kept.insert(id);
	}
	return kept;
}

void SemanticAnalyzer::CheckIf(IfStatement& stmt)
{
	if (IsTypeTest(*stmt.condition)) {
		bool verdict = false;
		if (!EvalTypeTest(*stmt.condition, verdict)) return;

		stmt.staticResult = verdict ? 1 : 0;
		Statement* taken = verdict ? stmt.thenBranch.get() : stmt.elseBranch.get();
		if (taken) CheckStatement(*taken);
		return;
	}

	const Type* condType = CheckExpr(stmt.condition);
	if (!IsError(condType) && condType != mTypes.Bool())
		Error(stmt.condition->line, stmt.condition->column,
			  (stmt.contract.empty() ? std::string("an 'if'") : "the '" + stmt.contract + "'")
			  + " condition must be Bool, but this is " + condType->name);

	std::vector<int> whenTrue, whenFalse;
	CollectNullChecks(*stmt.condition, whenTrue, whenFalse);

	auto savedAssigned = mAssigned;
	auto savedNarrowed = mNarrowed;
	bool savedReachable = mReachable;

	bool thenReachable = false;
	auto thenAssigned = mAssigned;
	auto thenNarrowed = savedNarrowed;
	if (stmt.thenBranch) {
		mReachable = savedReachable;
		for (int id : whenTrue) mNarrowed.insert(id);
		CheckStatement(*stmt.thenBranch);
		thenReachable = mReachable;
		thenAssigned = mAssigned;
		thenNarrowed = Surviving(savedNarrowed);
		mNarrowed = savedNarrowed;
	}

	bool elseReachable = savedReachable;
	auto elseAssigned = savedAssigned;
	auto elseNarrowed = savedNarrowed;
	if (stmt.elseBranch) {
		mAssigned = savedAssigned;
		mReachable = savedReachable;
		for (int id : whenFalse) mNarrowed.insert(id);
		CheckStatement(*stmt.elseBranch);
		elseReachable = mReachable;
		elseAssigned = mAssigned;
		elseNarrowed = Surviving(savedNarrowed);
		mNarrowed = savedNarrowed;
	}

	if (thenReachable && !elseReachable) mNarrowed = thenNarrowed;
	else if (elseReachable && !thenReachable) mNarrowed = elseNarrowed;
	else {
		mNarrowed.clear();
		for (int id : thenNarrowed)
			if (elseNarrowed.count(id)) mNarrowed.insert(id);
	}

	if (thenReachable && elseReachable) {
		mReachable = true;
		std::set<int> both;
		for (int id : thenAssigned)
			if (elseAssigned.count(id)) both.insert(id);
		mAssigned = both;
	}
	else if (thenReachable) {
		mReachable = true; mAssigned = thenAssigned;
	}
	else if (elseReachable) {
		mReachable = true; mAssigned = elseAssigned;
	}
	else {
		mReachable = false; mAssigned = savedAssigned;
	}

	if (!thenReachable && !stmt.elseBranch) {
		for (int id : whenFalse) mNarrowed.insert(id);
	}
	else if (!elseReachable && stmt.elseBranch) {
		for (int id : whenTrue) mNarrowed.insert(id);
	}
}

void SemanticAnalyzer::CheckWhile(WhileStatement& stmt)
{
	std::set<std::string> writes;
	CollectWrites(&stmt, writes);
	DropNarrowing(writes);

	const Type* condType = CheckExpr(stmt.condition);
	if (!IsError(condType) && condType != mTypes.Bool())
		Error(stmt.condition->line, stmt.condition->column,
			  "a 'while' condition must be Bool, but this is " + condType->name);

	auto savedAssigned = mAssigned;
	bool savedReachable = mReachable;

	if (stmt.body) {
		mReachable = true;
		mLoopDepth++;
		CheckStatement(*stmt.body);
		mLoopDepth--;
	}

	mAssigned = savedAssigned;
	mReachable = savedReachable;
}

void SemanticAnalyzer::CheckFor(ForStatement& stmt)
{
	auto outerAssigned = mAssigned;
	bool outerReachable = mReachable;

	PushScope();

	if (stmt.init) CheckStatement(*stmt.init);
	auto afterInit = mAssigned;

	std::set<std::string> writes;
	CollectWrites(stmt.condition.get(), writes);
	CollectWrites(stmt.step.get(), writes);
	CollectWrites(stmt.body.get(), writes);
	DropNarrowing(writes);

	if (stmt.condition) {
		const Type* condType = CheckExpr(stmt.condition);
		if (!IsError(condType) && condType != mTypes.Bool())
			Error(stmt.condition->line, stmt.condition->column,
				  "a 'for' condition must be Bool, but this is " + condType->name);
	}

	if (stmt.step) {
		CheckStatement(*stmt.step);
		mAssigned = afterInit;
	}

	if (stmt.body) {
		mReachable = true;
		mLoopDepth++;
		CheckStatement(*stmt.body);
		mLoopDepth--;
		mAssigned = afterInit;
	}

	PopScope();

	mAssigned = outerAssigned;
	mReachable = outerReachable;
}

void SemanticAnalyzer::CheckForRange(ForRange& stmt)
{
	const Type* startType = CheckExpr(stmt.start);
	const Type* counterType = mTypes.Int();

	if (stmt.end) {
		const Type* endType = CheckExpr(stmt.end);

		if (!IsError(startType) && startType != mTypes.Int())
			Error(stmt.start->line, stmt.start->column,
				  "the start of a range must be Int, but this is " + startType->name);
		if (!IsError(endType) && endType != mTypes.Int())
			Error(stmt.end->line, stmt.end->column,
				  "the end of a range must be Int, but this is " + endType->name);
	}
	else if (startType->kind == TypeKind::Array) {
		counterType = startType->element;
	}
	else {
		counterType = mTypes.Error();
		if (!IsError(startType))
			Error(stmt.start->line, stmt.start->column,
				  "'for ... in' needs an array or a range like 0..10, but this is " + startType->name);
	}

	auto outerAssigned = mAssigned;
	bool outerReachable = mReachable;

	PushScope();

	Symbol counter{ SymbolKind::Variable, stmt.name, counterType, true,
					stmt.line, stmt.column, mNextSymbolId++ };
	std::set<std::string> writes;
	CollectWrites(stmt.body.get(), writes);
	DropNarrowing(writes);

	Current().Declare(counter);
	stmt.symbolId = counter.id;
	mAssigned.insert(counter.id);

	if (stmt.body) {
		mReachable = true;
		mLoopDepth++;
		CheckStatement(*stmt.body);
		mLoopDepth--;
	}

	PopScope();

	mAssigned = outerAssigned;
	mReachable = outerReachable;
}

void SemanticAnalyzer::CheckReturn(ReturnStatement& stmt)
{
	if (!mInFunction) {
		Error(stmt.line, stmt.column, "'return' is only allowed inside a function");
		if (stmt.value) CheckExpr(stmt.value);
		return;
	}

	if (mHasEnsure && mContractDepth == 0 && &stmt != mFinalReturn) {
		Error(stmt.line, stmt.column,
			  "a function with 'ensure' can only return at its end or inside a fallback, so the check is never skipped");
	}

	if (mCurrentReturnType == mTypes.Void() || mCurrentReturnType == nullptr) {
		if (stmt.value) {
			const Type* valueType = CheckExpr(stmt.value);
			if (!IsError(valueType))
				Error(stmt.value->line, stmt.value->column,
					  "this function returns Void, but you wrote 'return <value>'");
		}
		mReachable = false;
		return;
	}

	if (!stmt.value) {
		Error(stmt.line, stmt.column,
			  "this function returns " + mCurrentReturnType->name
			  + ", but you wrote 'return' with no value");
		return;
	}

	const Type* valueType = CheckExpr(stmt.value, mCurrentReturnType);
	if (IsError(valueType)) return;
	if (valueType == mTypes.Void()) {
		Error(stmt.value->line, stmt.value->column, "a Void value can't be returned");
		return;
	}
	if (!Coerce(stmt.value, mCurrentReturnType)) {
		Error(stmt.value->line, stmt.value->column,
			  "cannot return a " + valueType->name + " from a function that returns "
			  + mCurrentReturnType->name + ConversionHint(valueType, mCurrentReturnType));
	}
	mReachable = false;
}

void SemanticAnalyzer::CheckTry(TryStatement& stmt)
{
        auto savedAssigned = mAssigned;
        auto savedNarrowed = mNarrowed;
        int savedLoopDepth = mLoopDepth;

        if (stmt.tryBody) {
                mReachable = true;
                mLoopDepth = savedLoopDepth;
                CheckStatement(*stmt.tryBody);
        }
        auto afterTryAssigned = mAssigned;
        bool afterTryReachable = mReachable;

        std::set<std::string> writes;
        CollectWrites(stmt.tryBody.get(), writes);
        mNarrowed = savedNarrowed;
        DropNarrowing(writes);
        savedNarrowed = mNarrowed;
        for (const CatchClause& clause : stmt.catches)
                CollectWrites(clause.body.get(), writes);

        std::vector<std::pair<std::set<int>, bool>> catchOutcomes;
        bool anyCatchReachable = false;
        for (CatchClause& clause : stmt.catches) {
                mAssigned = savedAssigned;
                mReachable = true;
                mNarrowed = savedNarrowed;
                mLoopDepth = savedLoopDepth;

                PushScope();

				const Type* catchType = mTypes.ErrorType();
				if (clause.typeName == "String") {
						catchType = mTypes.String();
				}
				else if (!clause.typeName.empty()) {
                        catchType = ResolveType(clause.typeName, clause.line, clause.column, false);
                        if (IsError(catchType)) {
                                PopScope();
                                catchOutcomes.push_back({ mAssigned, false });
                                continue;
                        }
						if (!catchType->IsUserType() || !HasMessageField(catchType)) {
                                Error(clause.line, clause.column,
										  "catch type '" + catchType->name + "' is not an exception; an exception is a String or a Struct or a Class with a String field 'message'");
                        }
                }
                clause.type = catchType;

                Symbol symbol{ SymbolKind::Parameter, clause.name, catchType, true, clause.line, clause.column, mNextSymbolId++ };
                Current().Declare(symbol);
                clause.symbolId = symbol.id;
                mAssigned.insert(symbol.id);

                if (clause.body)
                        CheckStatement(*clause.body);

                PopScope();
                catchOutcomes.push_back({ mAssigned, mReachable });
                if (mReachable) anyCatchReachable = true;
        }

        mNarrowed = savedNarrowed;
        DropNarrowing(writes);
        savedNarrowed = mNarrowed;
        if (anyCatchReachable) {
                bool first = !afterTryReachable;
                std::set<int> all = first ? savedAssigned : afterTryAssigned;
                for (const auto& outcome : catchOutcomes) {
                        if (!outcome.second) continue;
                        if (first) {
                                all = outcome.first;
                                first = false;
                                continue;
                        }
                        std::erase_if(all, [&](int id) { return !outcome.first.count(id); });
                }
                mAssigned = all;
                mReachable = true;
        }
        else {
                mAssigned = afterTryReachable ? afterTryAssigned : savedAssigned;
                mReachable = afterTryReachable;
        }

        if (stmt.finallyBody) {
                auto afterCatches = mAssigned;
                mReachable = true;
                mLoopDepth = savedLoopDepth;
                mAssigned = savedAssigned;
                mNarrowed = savedNarrowed;
                CheckStatement(*stmt.finallyBody);
                mAssigned.insert(afterCatches.begin(), afterCatches.end());
        }
        else {
                mLoopDepth = savedLoopDepth;
        }
}

void SemanticAnalyzer::CheckThrow(ThrowStatement& stmt)
{
        const Type* valueType = CheckExpr(stmt.value);
        if (IsError(valueType)) {
                mReachable = false;
                return;
        }
		if (valueType == mTypes.String()) {
				mReachable = false;
				return;
		}
        if (valueType == mTypes.Void()) {
                Error(stmt.value->line, stmt.value->column, "a Void value can't be thrown");
        }
		else if (!valueType->IsUserType()) {
				Error(stmt.value->line, stmt.value->column,
						  "cannot throw a " + valueType->name + "; an exception is a String or a Struct or a Class with a String field 'message'");
		}
		else if (!HasMessageField(valueType)) {
                Error(stmt.value->line, stmt.value->column,
						  "a thrown " + valueType->name + " needs a String field 'message'; print and catch (e: String) use it");
        }
        mReachable = false;
}

const Type* SemanticAnalyzer::ResolveType(const std::string& name, int line, int column, bool allowVoid)
{
	if (name == "Void") {
		if (allowVoid) return mTypes.Void();
		Error(line, column, "Void can only be used as a return type");
		return mTypes.Error();
	}
	if (name.rfind("Void[", 0) == 0) {
		Error(line, column, "arrays of Void are not allowed");
		return mTypes.Error();
	}

	const Type* type = mTypes.Find(name);
	if (type) return type;

	Error(line, column, UnknownTypeText(name));
	return mTypes.Error();
}

std::string SemanticAnalyzer::UnknownTypeText(const std::string& name)
{
	const std::string baseName = name.substr(0, name.find('['));
	std::string message = "unknown type '" + baseName + "'";

	std::string capitalized = baseName;
	if (!capitalized.empty())
		capitalized[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(capitalized[0])));
	if (capitalized != baseName && mTypes.Find(capitalized))
		message += "; did you mean '" + capitalized + "'?";
	else if (baseName.size() == 1 && std::isupper(static_cast<unsigned char>(baseName[0])))
		message += "; a type parameter like '" + baseName + "' only exists inside the generic function that declares it";

	return message;
}

bool SemanticAnalyzer::CategoryHolds(const std::string& category, const Type* type) const
{
	if (category == "Array") return type->kind == TypeKind::Array;
	if (category == "Nullable") return type->kind == TypeKind::Nullable;
	if (category == "Numeric") return type->IsNumeric();
	if (category == "Struct") return type->kind == TypeKind::Struct;
	if (category == "Class") return type->kind == TypeKind::Class;
        if (category == "Enum") return type->kind == TypeKind::Enum;
	return false;
}

bool SemanticAnalyzer::LooksLikeType(const Expression& expr)
{
	if (dynamic_cast<const TypeExpr*>(&expr)) return true;

	auto* ident = dynamic_cast<const IdentExpr*>(&expr);
	if (!ident) return false;
	if (Current().Lookup(ident->name)) return false;
	if (this->mTypes.Find(ident->name)) return true;
	return IsCategoryName(ident->name);
}

bool SemanticAnalyzer::IsTypeTest(const Expression& expr)
{
	if (auto* binary = dynamic_cast<const BinaryExpr*>(&expr)) {
		if (binary->op == "==" || binary->op == "!=")
			return LooksLikeType(*binary->left) || LooksLikeType(*binary->right);
		if (binary->op == "and" || binary->op == "or")
			return IsTypeTest(*binary->left) || IsTypeTest(*binary->right);
		return false;
	}
	if (auto* unary = dynamic_cast<const UnaryExpr*>(&expr))
		return unary->op == "not" && IsTypeTest(*unary->operand);
	return false;
}

bool SemanticAnalyzer::ReadTypeOperand(const Expression& expr, TypeOperand& out)
{
	if (auto* literal = dynamic_cast<const TypeExpr*>(&expr)) {
                if (literal->typeName == "Struct" || literal->typeName == "Class"
                        || literal->typeName == "Enum") {
			out.category = literal->typeName;
			return true;
		}
		const Type* type = ResolveType(literal->typeName, literal->line, literal->column, true);
		if (IsError(type)) return false;
		out.type = type;
		return true;
	}

	if (auto* ident = dynamic_cast<const IdentExpr*>(&expr)) {
		if (const Symbol* variable = Current().Lookup(ident->name)) {
			Error(ident->line, ident->column,
				  "'" + ident->name + "' is a " + variable->type->name
				  + " variable, but a type test compares types; write something like T == Int");
			return false;
		}
		if (const Type* type = mTypes.Find(ident->name)) {
			out.type = type;
			return true;
		}
		if (IsCategoryName(ident->name)) {
			out.category = ident->name;
			return true;
		}
		Error(ident->line, ident->column, UnknownTypeText(ident->name));
		return false;
	}

	Error(expr.line, expr.column,
		  "a type can only be compared with another type here, not with the value " + expr.ToString()
		  + "; write something like T == Int");
	return false;
}

bool SemanticAnalyzer::EvalTypeTest(const Expression& expr, bool& result)
{
	if (auto* unary = dynamic_cast<const UnaryExpr*>(&expr)) {
		bool inner = false;
		if (!EvalTypeTest(*unary->operand, inner)) return false;
		result = !inner;
		return true;
	}

	auto* binary = dynamic_cast<const BinaryExpr*>(&expr);
	if (!binary) return false;

	if (binary->op == "and" || binary->op == "or") {
		for (const Expression* side : { binary->left.get(), binary->right.get() }) {
			if (!IsTypeTest(*side)) {
				Error(side->line, side->column,
					  "a type test can't be mixed with a run-time condition under '" + binary->op
					  + "'; nest two ifs instead");
				return false;
			}
		}
		bool left = false;
		bool right = false;
		const bool leftOk = EvalTypeTest(*binary->left, left);
		const bool rightOk = EvalTypeTest(*binary->right, right);
		if (!leftOk || !rightOk) return false;
		result = (binary->op == "and") ? (left && right) : (left || right);
		return true;
	}

	TypeOperand left;
	TypeOperand right;
	const bool leftOk = ReadTypeOperand(*binary->left, left);
	const bool rightOk = ReadTypeOperand(*binary->right, right);
	if (!leftOk || !rightOk) return false;

	if (!left.category.empty() && !right.category.empty()) {
		Error(binary->line, binary->column,
			  "both sides are categories (" + left.category + " and " + right.category
			  + "); compare a type with a category, like T == " + left.category);
		return false;
	}

	bool same = false;
	if (left.type && right.type)
		same = left.type == right.type;
	else if (left.type)
		same = CategoryHolds(right.category, left.type);
	else
		same = CategoryHolds(left.category, right.type);

	result = (binary->op == "==") ? same : !same;
	return true;
}

const Type* SemanticAnalyzer::CheckTypeExpr(TypeExpr& expr)
{
	Error(expr.line, expr.column,
		  "'" + expr.typeName + "' is a type, not a value; types can only be compared directly in an 'if' condition, like if (T == "
		  + expr.typeName + ")");
	return mTypes.Error();
}

void SemanticAnalyzer::CheckVarDecl(VarDeclStatement& decl, SymbolKind kind)
{
	const Type* declared = nullptr;
	if (!decl.typeName.empty())
		declared = ResolveType(decl.typeName, decl.line, decl.column, false);

	const Type* type = declared;

	if (decl.isRef) {
		decl.resolvedType = CheckRefVariable(decl, declared);
		if (kind == SymbolKind::Global) {
			if (Symbol* symbol = Current().Lookup(decl.name)) symbol->kind = SymbolKind::Global;
		}
		return;
	}

	if (decl.init) {
		const Type* initType = CheckExpr(decl.init, declared);

		if (!decl.isMutable && initType == mTypes.Null()) {
			Error(decl.init->line, decl.init->column,
				  "cannot initialize immutable variable '" + decl.name + "' with null; use 'var' instead");
			type = mTypes.Error();
		}
		else if (declared) {
			if (!IsError(declared) && !IsError(initType) && !Coerce(decl.init, declared)) {
				Error(decl.init->line, decl.init->column,
					  "cannot initialize '" + decl.name + "' (" + declared->name + ") with a value of type "
					  + initType->name + ConversionHint(initType, declared));
			}
		}
		else {
			type = initType;
			if (initType == mTypes.Void()) {
				Error(decl.init->line, decl.init->column,
					  "cannot initialize '" + decl.name + "' with a Void value");
				type = mTypes.Error();
			}
		}
	}
	else if (declared) {
		if (declared->kind == TypeKind::Nullable) {
			type = declared;
			auto nullExpr = std::make_unique<NullExpr>(decl.line, decl.column);
			nullExpr->type = mTypes.Null();
			decl.init = std::move(nullExpr);
			Coerce(decl.init, declared);
		}
		else {
			type = declared;
			if (!IsError(declared) && (declared->kind == TypeKind::Class || declared->kind == TypeKind::Function)) {
				Error(decl.line, decl.column,
					  "'" + decl.name + "' needs an initializer; " + declared->name + " has no default value");
			}
		}
	}

	if (!type) type = mTypes.Error();
	decl.resolvedType = type;

	Symbol symbol{ kind, decl.name, type, decl.isMutable, decl.line, decl.column, mNextSymbolId++ };
	if (!Current().Declare(symbol)) {
		const Symbol* first = Current().LookupLocal(decl.name);
		Error(decl.line, decl.column,
			  "'" + decl.name + "' is already declared in this scope (line " + std::to_string(first->line) + ")");
	}
	decl.symbolId = symbol.id;

	const bool needsValue = !decl.init
		&& (type == mTypes.Int() || type == mTypes.Float() || type == mTypes.Bool()
			|| type == mTypes.String() || type->kind == TypeKind::Enum);
	if (!needsValue) mAssigned.insert(symbol.id);
}

const Type* SemanticAnalyzer::CheckExpr(ExpressionPointer& slot, const Type* expected)
{
	if (mInInvariant) {
		if (auto* named = dynamic_cast<IdentExpr*>(slot.get())) {
			for (const FieldInfo& field : mCurrentType->fields) {
				if (field.name != named->name) continue;
				const int line = named->line;
				const int column = named->column;
				slot = std::make_unique<MemberExpr>(
					std::make_unique<IdentExpr>("self", line, column), field.name, line, column);
				break;
			}
		}
	}

	Expression& e = *slot;
	const Type* result = mTypes.Error();

	if (dynamic_cast<IntExpr*>(&e))
		result = mTypes.Int();
	else if (dynamic_cast<FloatExpr*>(&e))
		result = mTypes.Float();
	else if (dynamic_cast<BoolExpr*>(&e))
		result = mTypes.Bool();
	else if (dynamic_cast<StringExpr*>(&e))
		result = mTypes.String();
	else if (dynamic_cast<NullExpr*>(&e))
		result = mTypes.Null();
	else if (auto* ident = dynamic_cast<IdentExpr*>(&e))
		result = CheckIdent(*ident, expected);
	else if (auto* unary = dynamic_cast<UnaryExpr*>(&e))
		result = CheckUnary(*unary);
	else if (auto* binary = dynamic_cast<BinaryExpr*>(&e))
		result = CheckBinary(*binary);
	else if (auto* call = dynamic_cast<CallExpr*>(&e)) {
		bool answer = false;
		if (CheckIsRef(*call, answer)) {
			auto flag = std::make_unique<BoolExpr>(answer, e.line, e.column);
			flag->type = mTypes.Bool();
			slot = std::move(flag);
			return mTypes.Bool();
		}
		result = CheckCall(*call);
		if (mInInvariant && call->target && call->target->isMethod)
			Error(call->line, call->column, "an invariant cannot call methods");
	}
	else if (auto* index = dynamic_cast<IndexExpr*>(&e))
		result = CheckIndex(*index);
	else if (auto* array = dynamic_cast<ArrayExpr*>(&e))
		result = CheckArray(*array, expected);
        else if (auto* member = dynamic_cast<MemberExpr*>(&e)) {
                const Type* enumValue = TryEnumValue(slot, *member);
                if (enumValue)
                        return enumValue;
		result = CheckMember(*member);
        }
        else if (auto* enumValue = dynamic_cast<EnumValueExpr*>(&e))
                result = CheckEnumValue(*enumValue);
	else if (auto* cast = dynamic_cast<CastExpr*>(&e))
		result = CheckCast(*cast);
	else if (auto* interp = dynamic_cast<InterpolatedExpr*>(&e))
		result = CheckInterpolated(*interp);
	else if (auto* tern = dynamic_cast<TernaryExpr*>(&e))
		result = CheckTernary(*tern);
	else if (auto* nc = dynamic_cast<NullCoalesceExpr*>(&e))
		result = CheckNullCoalesce(*nc);
	else if (auto* nam = dynamic_cast<NullAwareMemberExpr*>(&e))
		result = CheckNullAwareMember(*nam);
	else if (auto* sl = dynamic_cast<StructLiteralExpr*>(&e))
		result = CheckStructLiteral(*sl);
	else if (auto* typeExpr = dynamic_cast<TypeExpr*>(&e))
		result = CheckTypeExpr(*typeExpr);

	e.type = result;

	if (auto* ident = dynamic_cast<IdentExpr*>(&e)) {
		if (!mInAssignTarget && ident->symbolId >= 0 && result->kind == TypeKind::Nullable
			&& mNarrowed.count(ident->symbolId))
		{
			const Type* underlying = result->GetUnderlying();
			auto cast = std::make_unique<CastExpr>(std::move(slot), underlying->name, e.line, e.column);
			cast->type = underlying;
			cast->isImplicit = true;
			slot = std::move(cast);
			return underlying;
		}
	}
	return result;
}

const FunctionSymbol* SemanticAnalyzer::FunctionOfType(const std::string& name, const Type* wanted) const
{
	const FunctionSymbol* found = nullptr;
	for (const FunctionSymbol* function : mFunctions.FindByName(name)) {
		if (function->isMethod) continue;
		if (function->params != wanted->params || function->returnType != wanted->returnType) continue;
		bool takesRef = false;
		for (bool ref : function->paramRefs)
			takesRef = takesRef || ref;
		if (takesRef) continue;
		if (found && found->params != function->params)
			return nullptr;
		found = function;
	}
	return found;
}

const Type* SemanticAnalyzer::FunctionHint(const CallExpr& call, std::size_t index)
{
	auto* callee = dynamic_cast<IdentExpr*>(call.callee.get());
	if (!callee || !call.typeArgs.empty()) return nullptr;
	if (Current().Lookup(callee->name)) return nullptr;

	if (index >= call.args.size()) return nullptr;
	auto* argument = dynamic_cast<IdentExpr*>(call.args[index].get());
	if (!argument || Current().Lookup(argument->name)) return nullptr;
	if (mFunctions.FindByName(argument->name).empty()) return nullptr;

	const Type* found = nullptr;
	for (const FunctionSymbol* function : mFunctions.FindByName(callee->name)) {
		if (function->isMethod || index >= function->params.size()) continue;
		const Type* param = function->params[index];
		if (param->kind != TypeKind::Function) continue;
		if (found && found != param) return nullptr;
		found = param;
	}
	return found;
}

const Type* SemanticAnalyzer::CheckIdent(IdentExpr& ident, const Type* expected)
{
	const Symbol* symbol = Current().Lookup(ident.name);
	if (symbol) {
		ident.symbolId = symbol->id;
		ident.isGlobal = (symbol->kind == SymbolKind::Global);
		if (symbol->kind == SymbolKind::Variable && !mAssigned.count(symbol->id) && !mInAssignTarget)
			Error(ident.line, ident.column,
				  "variable '" + ident.name + "' is used before being assigned a value");
		return symbol->type;
	}

	std::vector<const NativeConstant*> found;
	for (const std::string& library : mImported) {
		const NativeConstant* constant = mNatives.FindConstant(library, ident.name);
		if (constant) found.push_back(constant);
	}
	if (found.size() == 1) {
		ident.constant = found[0];
		return found[0]->type;
	}
	if (found.size() > 1) {
		Error(ident.line, ident.column,
			  "'" + ident.name + "' exists in more than one library; write " + found[0]->library
			  + "." + ident.name + " or " + found[1]->library + "." + ident.name);
		return mTypes.Error();
	}

	const NativeConstant* hidden = mNatives.FindConstant(ident.name);
	if (hidden) {
		Error(ident.line, ident.column,
			  "'" + ident.name + "' is in library '" + hidden->library + "'; add: import \"" + hidden->library + "\";");
		return mTypes.Error();
	}
	if (!mFunctions.FindByName(ident.name).empty()) {
		if (expected && expected->kind == TypeKind::Function) {
			const FunctionSymbol* match = FunctionOfType(ident.name, expected);
			if (match) {
				ident.function = match;
				return expected;
			}
			Error(ident.line, ident.column,
				  "no overload of '" + ident.name + "' matches " + expected->name
				  + "; a Function parameter takes a fn with the same parameters and return type");
			return mTypes.Error();
		}
		Error(ident.line, ident.column,
			  "'" + ident.name + "' is a function; call it like " + ident.name + "(...)");
		return mTypes.Error();
	}
	const Type* asType = mTypes.Find(ident.name);
	if (asType && asType->IsUserType()) {
		Error(ident.line, ident.column,
			  "'" + ident.name + "' is a type, not a value; build one with " + ident.name + "(...)");
		return mTypes.Error();
	}
        if (asType && asType->kind == TypeKind::Enum) {
                Error(ident.line, ident.column,
                          "'" + ident.name + "' is an enum type, not a value; write " + ident.name + ".ValueName");
                return mTypes.Error();
        }

	std::vector<std::string> options;
	for (Scope* scope = &Current(); scope != nullptr; scope = scope->Parent()) {
		std::vector<std::string> names = scope->Names();
		options.insert(options.end(), names.begin(), names.end());
	}
	Error(ident.line, ident.column, "unknown name '" + ident.name + "'" + DidYouMean(ident.name, options));
	return mTypes.Error();
}

const Type* SemanticAnalyzer::CheckUnary(UnaryExpr& unary)
{
	const Type* operand = CheckExpr(unary.operand);
	if (IsError(operand)) return mTypes.Error();

	if (unary.op == "not") {
		if (operand == mTypes.Bool()) return mTypes.Bool();
		const std::string subject = unary.isValidation ? "validate needs a true/false check" : "'not' needs a Bool";
		Error(unary.line, unary.column, subject + ", but this is " + operand->name);
		return mTypes.Error();
	}

	if (operand->IsNumeric()) return operand;

	if (operand->IsUserType()) {
		const FunctionSymbol* function = FindOperator("operator-", { operand });
		if (function) {
			unary.userOperator = function;
			return function->returnType;
		}
		Error(unary.line, unary.column,
			  "unary '-' is not defined for " + operand->name
			  + "; you can add: fn operator-(a: " + operand->name + ") -> " + operand->name);
		return mTypes.Error();
	}

	Error(unary.line, unary.column, "unary '-' cannot be applied to " + operand->name);
	return mTypes.Error();
}

const Type* SemanticAnalyzer::BinaryResult(const std::string& op, const Type* left, const Type* right) const
{
	const bool bothNumeric = left->IsNumeric() && right->IsNumeric();
	const bool sameBasic = (left == right) &&
		(left->kind == TypeKind::Int || left->kind == TypeKind::Float ||
		 left->kind == TypeKind::Bool || left->kind == TypeKind::String);

	const bool leftIsNull = (left == mTypes.Null());
	const bool rightIsNull = (right == mTypes.Null());
	const bool eitherNull = leftIsNull || rightIsNull;

	if (op == "and" || op == "or") {
		if (left == mTypes.Bool() && right == mTypes.Bool()) return mTypes.Bool();
		return nullptr;
	}

	if (op == "+") {
		if (left == mTypes.String() && right == mTypes.String()) return mTypes.String();
		if (bothNumeric) return (left == mTypes.Float() || right == mTypes.Float()) ? mTypes.Float() : mTypes.Int();
		return nullptr;
	}
	if (op == "-" || op == "*" || op == "/") {
		if (bothNumeric) return (left == mTypes.Float() || right == mTypes.Float()) ? mTypes.Float() : mTypes.Int();
		return nullptr;
	}
	if (op == "%") {
		if (left == mTypes.Int() && right == mTypes.Int()) return mTypes.Int();
		return nullptr;
	}

	if (op == "<" || op == "<=" || op == ">" || op == ">=") {
		if (bothNumeric) return mTypes.Bool();
		if (left == mTypes.String() && right == mTypes.String()) return mTypes.Bool();
                if (left == right && left->kind == TypeKind::Enum) return mTypes.Bool();
		return nullptr;
	}
	if (op == "==" || op == "!=") {
		if (bothNumeric || sameBasic || eitherNull) return mTypes.Bool();
                if (left == right && left->kind == TypeKind::Enum) return mTypes.Bool();
		return nullptr;
	}
	return nullptr;
}

const Type* SemanticAnalyzer::CheckBinary(BinaryExpr& binary)
{
	const bool strict = binary.op == "===" || binary.op == "!==";
	bool viaPointsTo = false;
	if (strict || binary.op == "==" || binary.op == "!=") {
		for (ExpressionPointer* side : { &binary.left, &binary.right }) {
			auto* call = dynamic_cast<CallExpr*>(side->get());
			if (!call || !call->args.empty() || !call->typeArgs.empty()) continue;
			if (!RefReceiver(*call->callee, "pointsTo")) continue;
			ExpressionPointer object = std::move(static_cast<MemberExpr*>(call->callee.get())->object);
			*side = std::move(object);
			viaPointsTo = true;
		}
	}
	if (strict || viaPointsTo)
		return CheckIdentity(binary, viaPointsTo);

	const Type* left = CheckExpr(binary.left);
	const Type* right = CheckExpr(binary.right);
	if (IsError(left) || IsError(right)) return mTypes.Error();

	if (left == mTypes.Void() || right == mTypes.Void()) {
		Error(binary.line, binary.column, "a Void value can't be used with '" + binary.op + "'");
		return mTypes.Error();
	}

	const bool logic = (binary.op == "and" || binary.op == "or");
	if (!logic && (left->IsUserType() || right->IsUserType()))
		return CheckUserOperator(binary, left, right);

	if ((binary.op == "==" || binary.op == "!=") &&
		(left->kind == TypeKind::Nullable || right->kind == TypeKind::Nullable) &&
		left != mTypes.Null() && right != mTypes.Null())
	{
		const Type* target = (left->kind == TypeKind::Nullable) ? left : right;
		const Type* inner = target->GetUnderlying();
		const bool plainInner = inner == mTypes.Int() || inner == mTypes.Float() ||
			inner == mTypes.Bool() || inner == mTypes.String();
		const bool fits = (left == target || left == inner) && (right == target || right == inner);
		if (plainInner && fits) {
			Coerce(binary.left, target);
			Coerce(binary.right, target);
			return mTypes.Bool();
		}
	}

	const Type* result = BinaryResult(binary.op, left, right);
	if (!result) {
		std::string message = "operator '" + binary.op + "' cannot be applied to "
			+ left->name + " and " + right->name;

		if (binary.op == "+" && (left == mTypes.String() || right == mTypes.String()))
			message += "; to put a value inside text use \"${x}\"";
		else if (binary.op == "%" && (left == mTypes.Float() || right == mTypes.Float()))
			message += "; % only works on Int (math.fmod is the Float version)";
		else if (logic)
			message = "'" + binary.op + "' needs two Bool values, but this is " + left->name + " and " + right->name;

		Error(binary.line, binary.column, message);
		return mTypes.Error();
	}

	if (left == mTypes.Int() && right == mTypes.Float())
		Widen(binary.left);
	else if (left == mTypes.Float() && right == mTypes.Int())
		Widen(binary.right);

	return result;
}

const Type* SemanticAnalyzer::CheckUserOperator(BinaryExpr& binary, const Type* left, const Type* right)
{
	bool negated = false;
	std::string name = "operator" + binary.op;
	if (binary.op == "!=") {
		name = "operator==";
		negated = true;
	}

	const FunctionSymbol* function = FindOperator(name, { left, right });
	if (!function) {
		Error(binary.line, binary.column,
			  "operator '" + binary.op + "' is not defined for " + left->name + " and " + right->name
			  + "; you can add: fn " + name + "(a: " + left->name + ", b: " + right->name + ")");
		return mTypes.Error();
	}

	Coerce(binary.left, function->params[0]);
	Coerce(binary.right, function->params[1]);
	binary.userOperator = function;
	binary.negated = negated;
	return negated ? mTypes.Bool() : function->returnType;
}

const FunctionSymbol* SemanticAnalyzer::FindOperator(const std::string& name, const std::vector<const Type*>& args)
{
	std::vector<const FunctionSymbol*> pool;
	for (const FunctionSymbol* function : mFunctions.FindByName(name)) {
		if (function->library.empty()) pool.push_back(function);
	}

	ResolveResult result = ResolveCall(pool, args);
	if (result.status == ResolveStatus::Found) return result.function;
	return nullptr;
}

std::vector<const FunctionSymbol*> SemanticAnalyzer::VisibleFunctions(
	const std::string& name, const std::string& library) const
{
	std::vector<const FunctionSymbol*> pool;
	for (const FunctionSymbol* function : mFunctions.FindByName(name)) {
		if (function->isMethod) continue;

		if (!library.empty()) {
			if (function->library == library) pool.push_back(function);
		}
		else if (function->library.empty() || mImported.contains(function->library)) {
			pool.push_back(function);
		}
	}
	return pool;
}

const Type* SemanticAnalyzer::CheckCall(CallExpr& call)
{
	if (const Symbol* receiver = RefReceiver(*call.callee, "pointTo")) {
		auto* object = static_cast<MemberExpr*>(call.callee.get())->object.get();
		auto* ref = static_cast<IdentExpr*>(object);
		ref->symbolId = receiver->id;
		ref->isGlobal = (receiver->kind == SymbolKind::Global);
		ref->type = receiver->type;
		if (call.args.size() != 1 || !call.typeArgs.empty()) {
			Error(call.line, call.column, "'pointTo' takes one variable, like r.pointTo(x)");
			return mTypes.Error();
		}
		call.builtin = "pointTo";
		if (IsError(CheckExpr(call.args[0]))) return mTypes.Error();
		CheckRebind(*ref, call.args[0], call.line, call.column, "pointTo");
		return mTypes.Void();
	}
	if (RefReceiver(*call.callee, "pointsTo")) {
		Error(call.line, call.column,
			"'pointsTo()' can't be used on its own; compare it, like r.pointsTo() == x");
		return mTypes.Error();
	}

	std::vector<const Type*> argTypes;
	bool argsOk = true;
	for (std::size_t i = 0; i < call.args.size(); i++) {
		auto& arg = call.args[i];
		const Type* type = CheckExpr(arg, FunctionHint(call, i));
		if (IsError(type)) {
			argsOk = false;
		}
		else if (type == mTypes.Void()) {
			Error(arg->line, arg->column, "a Void value can't be passed as an argument");
			argsOk = false;
		}
		argTypes.push_back(type);
	}

	if (!call.typeArgs.empty()) {
		auto* named = dynamic_cast<IdentExpr*>(call.callee.get());
		if (!named) {
			Error(call.line, call.column, "type arguments can only follow a plain function name");
			return mTypes.Error();
		}
		if (!mGenerics.contains(named->name)) {
			std::string tail;
			if (!mFunctions.FindByName(named->name).empty())
				tail = "; to make it generic, declare it as fn " + named->name + "<T>(...)";
			Error(call.line, call.column,
				  "'" + named->name + "' is not a generic function, so it cannot take type arguments" + tail);
			return mTypes.Error();
		}
	}

	if (auto* ident = dynamic_cast<IdentExpr*>(call.callee.get())) {
		const Symbol* variable = Current().Lookup(ident->name);
		if (variable && variable->type->kind == TypeKind::Function) {
			ident->symbolId = variable->id;
			ident->isGlobal = (variable->kind == SymbolKind::Global);
			ident->type = variable->type;
			return CheckIndirectCall(call, variable->type, argsOk);
		}
		return CallByName(call, ident->name, "", argTypes, argsOk);
	}

	if (auto* member = dynamic_cast<MemberExpr*>(call.callee.get())) {
		auto* left = dynamic_cast<IdentExpr*>(member->object.get());
		if (left && !Current().Lookup(left->name) && KnownLibrary(left->name)) {
			if (!mImported.contains(left->name)) {
				Error(left->line, left->column,
					  "library '" + left->name + "' is not imported; add: import \"" + left->name + "\";");
				return mTypes.Error();
			}
			return CallByName(call, member->name, left->name, argTypes, argsOk);
		}

		const Type* objType = CheckExpr(member->object);
		if (IsError(objType)) return mTypes.Error();

		if ((member->name == "pointTo" || member->name == "pointsTo") && !objType->IsUserType()) {
			Error(call.line, call.column, "'" + member->name + "' only works on a ref variable or ref parameter");
			return mTypes.Error();
		}

		if (objType->kind == TypeKind::Array) {
			const std::set<std::string> changers = {
				"push", "pop", "insert", "remove",
				"resize", "reverse", "sort", "clear" };

			if (changers.contains(member->name)) {
				const std::string name = FrozenArray(member->object.get());
				if (!name.empty()) {
					Error(call.line, call.column,
						  "'" + member->name + "' would change the array '" + name + "', but it was declared with 'let'");
					return mTypes.Error();
				}
			}
			return CheckArrayMethod(call, objType->element, argTypes);
		}
		if (objType == mTypes.String())
			return CheckStringMethod(call, argTypes, argsOk);

		if (objType->IsUserType()) {
			for (std::size_t i = 0; i < objType->fields.size(); i++) {
				const FieldInfo& field = objType->fields[i];
				if (field.name != member->name || field.type->kind != TypeKind::Function) continue;
				member->fieldIndex = static_cast<int>(i);
				member->type = field.type;
				return CheckIndirectCall(call, field.type, argsOk);
			}
		}

		if (!objType->IsUserType()) {
			Error(call.line, call.column,
				  "a value of type " + objType->name + " has no methods");
			return mTypes.Error();
		}

		std::vector<const Type*> fullArgTypes;
		fullArgTypes.push_back(objType);
		for (const Type* t : argTypes) fullArgTypes.push_back(t);

		std::vector<const FunctionSymbol*> pool;
		for (const FunctionSymbol* fn : mFunctions.FindByName(member->name)) {
			if (!fn->isMethod || fn->owner != objType) continue;
			if (fn->name == "init") continue;
			pool.push_back(fn);
		}

		if (pool.empty()) {
			Error(call.line, call.column,
				  "'" + objType->name + "' has no method '" + member->name + "'");
			return mTypes.Error();
		}
		if (!argsOk) return mTypes.Error();

		ResolveResult result = ResolveCall(pool, fullArgTypes);
		if (result.status == ResolveStatus::NoMatch) {
			std::string message = "no method '" + member->name + "' on '" + objType->name
				+ "' matches (" + TypeList(argTypes) + "); candidates: ";
			for (std::size_t i = 0; i < pool.size(); i++) {
				if (i > 0) message += ", ";
				message += SignatureOf(*pool[i]);
			}
			Error(call.line, call.column, message);
			return mTypes.Error();
		}
		if (result.status == ResolveStatus::Ambiguous) {
			std::string message = "method call '" + member->name + "' on '" + objType->name
				+ "' (" + TypeList(argTypes) + ") is ambiguous; it fits: ";
			for (std::size_t i = 0; i < result.tied.size(); i++) {
				if (i > 0) message += ", ";
				message += SignatureOf(*result.tied[i]);
			}
			Error(call.line, call.column, message);
			return mTypes.Error();
		}

		const FunctionSymbol* function = result.function;
		if (function->isPrivate && mCurrentType != objType) {
			Error(call.line, call.column,
				  "method '" + member->name + "' of '" + objType->name + "' is private");
			return mTypes.Error();
		}
		for (std::size_t i = 0; i < call.args.size(); i++) {
			if (i + 1 < function->paramRefs.size() && function->paramRefs[i + 1])
				CheckRefArgument(call, *function, i + 1);
			else
				Coerce(call.args[i], function->params[i + 1]);
		}
		call.target = function;
		return function->returnType;
	}

	const Type* calleeType = CheckExpr(call.callee);
	if (calleeType->kind == TypeKind::Function)
		return CheckIndirectCall(call, calleeType, argsOk);

	Error(call.line, call.column, "this expression cannot be called");
	return mTypes.Error();
}

const Type* SemanticAnalyzer::CallByName(
	CallExpr& call,
	const std::string& name,
	const std::string& library,
	const std::vector<const Type*>& argTypes,
	bool argsOk)
{
	if (library.empty()) {
		const Type* asType = mTypes.Find(name);
		if (asType && asType->IsUserType())
			return CheckConstructor(call, asType, argsOk);
	}

	const bool isBuiltin = name == "tryParseInt" || name == "tryParseFloat" || name == "copy";
	if (isBuiltin && (library.empty() || library == "prelude") && !mGenerics.contains(name)) {
		std::vector<const FunctionSymbol*> own = VisibleFunctions(name, library);
		if (own.empty() || ResolveCall(own, argTypes).status == ResolveStatus::NoMatch) {
			const Type* result = CheckBuiltin(call, name, argTypes, argsOk, !own.empty());
			if (result)
				return result;
		}
	}

	if (name == "print" && library.empty() && call.args.size() == 1) {
		const Type* argType = call.args[0]->type;
		if (argType && argType->kind == TypeKind::Nullable) {
			const Type* underlying = argType->GetUnderlying();
			const bool printable = underlying == mTypes.Int() || underlying == mTypes.Float() ||
				underlying == mTypes.Bool() || underlying == mTypes.String();

			if (printable) {
				std::vector<std::string> parts = { "", "" };
				std::vector<ExpressionPointer> pieces;
				pieces.push_back(std::move(call.args[0]));

				auto text = std::make_unique<InterpolatedExpr>(std::move(parts), std::move(pieces), call.line, call.column);
				text->converters.assign(1, nullptr);
				text->type = mTypes.String();
				call.args[0] = std::move(text);

				std::vector<const Type*> newArgTypes = { mTypes.String() };
				return CallByName(call, name, library, newArgTypes, true);
			}
		}
	}

	if ((name == "print" || name == "write") && library.empty() && call.args.size() == 1
		&& argsOk && !mGenerics.contains(name))
	{
		const Type* argType = argTypes[0];
		const Type* plain = argType->kind == TypeKind::Nullable ? argType->GetUnderlying() : argType;

				if (plain->kind == TypeKind::Array || HasMessageField(plain)) {
						if (ResolveCall(VisibleFunctions(name, library), argTypes).status == ResolveStatus::NoMatch)
		{
			const FunctionSymbol* converter = nullptr;
			if (!TextConverter(argType, converter)) {
				Error(call.line, call.column, "cannot " + name + " a value of type " + argType->name);
				return mTypes.Error();
			}

			std::vector<std::string> parts = { "", "" };
			std::vector<ExpressionPointer> pieces;
			pieces.push_back(std::move(call.args[0]));

			auto text = std::make_unique<InterpolatedExpr>(std::move(parts), std::move(pieces), call.line, call.column);
			text->converters.assign(1, converter);
			text->type = mTypes.String();
			call.args[0] = std::move(text);

			return CallByName(call, name, library, { mTypes.String() }, true);
		}
	}
		}

	std::vector<const FunctionSymbol*> pool = VisibleFunctions(name, library);
	if (!call.typeArgs.empty()) pool.clear();

	const bool hasGeneric = library.empty() && mGenerics.contains(name);
	std::vector<GenericCandidate> candidates;
	std::vector<std::string> reasons;
	std::vector<std::string> whys;
	if (hasGeneric && argsOk) {
		for (FunctionStatement* generic : mGenerics.at(name)) {
			GenericCandidate candidate;
			std::string why;
			if (Deduce(call, *generic, argTypes, candidate, why))
				candidates.push_back(std::move(candidate));
			else {
				reasons.push_back(GenericSignature(*generic) + ": " + why);
				whys.push_back(why);
			}
		}
	}

	if (pool.empty() && !hasGeneric) {
		if (!library.empty()) {
			std::vector<std::string> options;
			for (const NativeFunction& f : mNatives.Functions())
				if (f.library == library) options.push_back(f.name);
			Error(call.line, call.column,
				  "library '" + library + "' has no function '" + name + "'" + DidYouMean(name, options));
			return mTypes.Error();
		}

		for (const FunctionSymbol* function : mFunctions.FindByName(name)) {
			if (!function->library.empty() && !function->isMethod) {
				Error(call.line, call.column,
					  "'" + name + "' is in library '" + function->library
					  + "'; add: import \"" + function->library + "\";");
				return mTypes.Error();
			}
		}

		const Symbol* variable = Current().Lookup(name);
		if (variable) {
			Error(call.line, call.column,
				  "'" + name + "' is a " + variable->type->name + " variable, not a function");
			return mTypes.Error();
		}

		Error(call.line, call.column, "unknown function '" + name + "'" + DidYouMean(name, mFunctions.Names()));
		return mTypes.Error();
	}

	if (!argsOk) return mTypes.Error();

	std::vector<const FunctionSymbol*> everything = pool;
	for (GenericCandidate& candidate : candidates)
		everything.push_back(&candidate.symbol);

	ResolveResult result = ResolveCall(everything, argTypes);

	if (result.status == ResolveStatus::NoMatch && pool.empty() && whys.size() == 1 && mGenerics.at(name).size() == 1) {
		Error(call.line, call.column,
			  "cannot call '" + GenericSignature(*mGenerics.at(name)[0]) + "' with ("
			  + TypeList(argTypes) + "): " + whys[0]);
		return mTypes.Error();
	}

	if (result.status == ResolveStatus::NoMatch) {
		std::string message = "no overload of '" + name + "' matches (" + TypeList(argTypes) + "); candidates: ";
		std::vector<std::string> shown;
		for (const FunctionSymbol* option : pool)
			shown.push_back(SignatureOf(*option));
		if (hasGeneric) {
			for (FunctionStatement* generic : mGenerics.at(name))
				shown.push_back(GenericSignature(*generic));
		}
		for (std::size_t i = 0; i < shown.size(); i++) {
			if (i > 0) message += ", ";
			message += shown[i];
		}
		for (const std::string& reason : reasons)
			message += "; " + reason;
		Error(call.line, call.column, message);
		return mTypes.Error();
	}

	if (result.status == ResolveStatus::Ambiguous) {
		std::string message = "call to '" + name + "' (" + TypeList(argTypes) + ") is ambiguous; it fits: ";
		for (std::size_t i = 0; i < result.tied.size(); i++) {
			if (i > 0) message += ", ";
			message += SignatureOf(*result.tied[i]);
		}
		Error(call.line, call.column, message);
		return mTypes.Error();
	}

	const FunctionSymbol* function = result.function;
	for (GenericCandidate& candidate : candidates) {
		if (&candidate.symbol == function) {
			function = Realize(candidate, call.line, call.column);
			break;
		}
	}
	if (!function) return mTypes.Error();

	for (std::size_t i = 0; i < call.args.size(); i++) {
		if (i < function->paramRefs.size() && function->paramRefs[i])
			CheckRefArgument(call, *function, i);
		else
			Coerce(call.args[i], function->params[i]);
	}

	call.target = function;
	return function->returnType;
}

bool SemanticAnalyzer::CheckRefArgument(CallExpr& call, const FunctionSymbol& function, std::size_t index)
{
	const std::size_t at = index - (function.isMethod ? 1 : 0);
	const Type* wanted = function.params[index];
	Expression& arg = *call.args[at];

	std::string name = "parameter " + std::to_string(at + 1);
	if (function.decl && at < function.decl->params.size())
		name = "parameter '" + function.decl->params[at].name + "'";

	if (!IsPlaceExpr(arg)) {
		Error(arg.line, arg.column,
			"reference " + name + " of '" + function.name
			+ "' needs a variable, because the function changes it; this is a value");
		return false;
	}

	bool mutablePlace = true;
	if (auto* ident = dynamic_cast<IdentExpr*>(&arg)) {
		const Symbol* symbol = Current().Lookup(ident->name);
		if (symbol) mutablePlace = symbol->isMutable || symbol->isRef;
	}
	else if (auto* member = dynamic_cast<MemberExpr*>(&arg)) {
		const Type* owner = member->object ? member->object->type : nullptr;
		if (owner && owner->kind == TypeKind::Nullable) owner = owner->GetUnderlying();
		if (owner && owner->IsUserType() && member->fieldIndex >= 0
			&& member->fieldIndex < static_cast<int>(owner->fields.size()))
			mutablePlace = owner->fields[member->fieldIndex].isMutable;
	}

	if (!mutablePlace || ThroughLetObject(arg) || InLetArray(arg)) {
		Error(arg.line, arg.column,
			"cannot pass an immutable variable to reference " + name
			+ " of '" + function.name + "'; it was declared with 'let'");
		return false;
	}

	if (arg.type != wanted) {
		Error(arg.line, arg.column,
			"reference " + name + " of '" + function.name + "' is a reference to "
			+ wanted->name + ", but this variable is " + arg.type->name);
		return false;
	}
	return true;
}

const Type* SemanticAnalyzer::CheckIndirectCall(CallExpr& call, const Type* calleeType, bool argsOk)
{
	call.indirect = calleeType;

	if (call.args.size() != calleeType->params.size()) {
		Error(call.line, call.column,
			"this Function takes " + std::to_string(calleeType->params.size())
			+ " argument" + (calleeType->params.size() == 1 ? "" : "s")
			+ ", but this call passes " + std::to_string(call.args.size()));
		return mTypes.Error();
	}
	if (!argsOk) return mTypes.Error();

	for (std::size_t i = 0; i < call.args.size(); i++) {
		if (!Coerce(call.args[i], calleeType->params[i])) {
			Error(call.args[i]->line, call.args[i]->column,
				"argument " + std::to_string(i + 1) + " of this Function is " + calleeType->params[i]->name
				+ ", but this is " + call.args[i]->type->name
				+ ConversionHint(call.args[i]->type, calleeType->params[i]));
		}
	}
	return calleeType->returnType;
}

bool SemanticAnalyzer::CheckIsRef(CallExpr& call, bool& answer)
{
	auto* ident = dynamic_cast<IdentExpr*>(call.callee.get());
	if (!ident || ident->name != "isRef" || !call.typeArgs.empty()) return false;
	if (!mFunctions.FindByName("isRef").empty()) return false;

	answer = false;
	if (call.args.size() != 1) {
		Error(call.line, call.column,
			"'isRef' takes one variable, but this call passes " + std::to_string(call.args.size()));
		return true;
	}

	auto* variable = dynamic_cast<IdentExpr*>(call.args[0].get());
	if (!variable) {
		Error(call.line, call.column,
			"'isRef' needs a variable name, like isRef(x); a value has no reference mode");
		return true;
	}

	const Symbol* symbol = Current().Lookup(variable->name);
	if (!symbol) {
		CheckExpr(call.args[0]);
		return true;
	}

	variable->symbolId = symbol->id;
	variable->isGlobal = (symbol->kind == SymbolKind::Global);
	answer = symbol->isRef;
	return true;
}

const Type* SemanticAnalyzer::CheckConstructor(CallExpr& call, const Type* type, bool argsOk)
{
	call.constructs = type;
	if (!argsOk) return type;

	if (type->kind == TypeKind::Struct) {
		if (call.args.size() > type->fields.size()) {
			Error(call.line, call.column,
				  "'" + type->name + "' needs at most " + std::to_string(type->fields.size())
				  + " value(s), one per field, but got " + std::to_string(call.args.size()));
			return type;
		}
		for (std::size_t i = 0; i < call.args.size(); i++) {
			const Type* fieldType = type->fields[i].type;
			const Type* argType = call.args[i]->type;
			if (IsError(fieldType)) continue;
			if (!Coerce(call.args[i], fieldType)) {
				Error(call.args[i]->line, call.args[i]->column,
					  "field '" + type->fields[i].name + "' of '" + type->name + "' is " + fieldType->name
					  + ", but this value is " + argType->name + ConversionHint(argType, fieldType));
			}
		}
		for (std::size_t i = call.args.size(); i < type->fields.size(); i++) {
			auto nullExpr = std::make_unique<NullExpr>(call.line, call.column);
			nullExpr->type = mTypes.Null();
			auto cast = std::make_unique<CastExpr>(std::move(nullExpr), type->fields[i].type->name, call.line, call.column);
			cast->type = type->fields[i].type;
			cast->isImplicit = true;
			call.args.push_back(std::move(cast));
		}
		return type;
	}

	std::vector<const FunctionSymbol*> inits;
	for (const FunctionSymbol* fn : mFunctions.FindByName("init")) {
		if (fn->isMethod && fn->owner == type)
			inits.push_back(fn);
	}

	if (inits.empty()) {
		if (!call.args.empty()) {
			Error(call.line, call.column,
				  "Class '" + type->name + "' has no 'fn init(...)' but got "
				  + std::to_string(call.args.size()) + " argument(s)");
		}
		return type;
	}

	std::vector<const Type*> argTypes;
	for (const auto& arg : call.args) argTypes.push_back(arg->type);

	auto strippedParams = [&](const FunctionSymbol* fn) {
		return std::vector<const Type*>(fn->params.begin() + 1, fn->params.end());
	};
	std::vector<std::pair<const FunctionSymbol*, std::vector<const Type*>>> views;
	for (const FunctionSymbol* fn : inits)
		views.push_back({ fn, strippedParams(fn) });

	ResolveStatus status = ResolveStatus::NoMatch;
	const FunctionSymbol* picked = nullptr;
	std::vector<const FunctionSymbol*> tied;
	{
		int bestCost = -1;
		for (auto& v : views) {
			if (v.second.size() != argTypes.size()) continue;
			int cost = 0;
			bool fits = true;
			for (std::size_t i = 0; i < argTypes.size(); i++) {
				const Type* a = argTypes[i];
				const Type* p = v.second[i];
				int c;
				if (a == p) c = 0;
				else if (a->kind == TypeKind::Int && p->kind == TypeKind::Float) c = 1;
				else { fits = false; break; }
				cost += c;
			}
			if (!fits) continue;
			if (bestCost == -1 || cost < bestCost) {
				bestCost = cost;
				tied.clear();
				tied.push_back(v.first);
			}
			else if (cost == bestCost) {
				tied.push_back(v.first);
			}
		}
		if (!tied.empty()) {
			picked = tied.front();
			status = tied.size() == 1 ? ResolveStatus::Found : ResolveStatus::Ambiguous;
		}
	}

	if (status == ResolveStatus::NoMatch) {
		std::string message = "no 'init' on '" + type->name + "' matches (" + TypeList(argTypes) + "); candidates: ";
		for (std::size_t i = 0; i < inits.size(); i++) {
			if (i > 0) message += ", ";
			message += type->name + ".init(" + TypeList(strippedParams(inits[i])) + ")";
		}
		Error(call.line, call.column, message);
		return type;
	}
	if (status == ResolveStatus::Ambiguous) {
		Error(call.line, call.column, "constructor for '" + type->name + "' is ambiguous; it fits: ");
		return type;
	}
	for (std::size_t i = 0; i < call.args.size(); i++)
		Coerce(call.args[i], picked->params[i + 1]);
	call.target = picked;
	return type;
}

const Type* SemanticAnalyzer::CheckArrayMethod(
	CallExpr& call,
	const Type* elementType,
	const std::vector<const Type*>& argTypes)
{
	auto* member = dynamic_cast<MemberExpr*>(call.callee.get());
	call.arrayMethod = member ? member->name : "";
	const std::string& name = call.arrayMethod;
	const std::size_t n = argTypes.size();

	auto want = [&](std::size_t count) -> bool {
		if (n != count) {
			Error(call.line, call.column,
				  "array method '" + name + "' takes " + std::to_string(count)
				  + " argument(s), but got " + std::to_string(n));
			return false;
		}
		return true;
	};

	if (name == "length") {
		if (!want(0)) return mTypes.Error();
		return mTypes.Int();
	}
	if (name == "push") {
		if (!want(1)) return mTypes.Error();
		if (IsError(argTypes[0])) return mTypes.Error();
		if (!Coerce(call.args[0], elementType)) {
			Error(call.args[0]->line, call.args[0]->column,
				  "push needs a " + elementType->name + ", but got " + argTypes[0]->name);
			return mTypes.Error();
		}
		return mTypes.ArrayOf(elementType);
	}
	if (name == "pop") {
		if (!want(0)) return mTypes.Error();
		return elementType;
	}
	if (name == "insert") {
		if (!want(2)) return mTypes.Error();
		if (argTypes[0] != mTypes.Int()) {
			Error(call.args[0]->line, call.args[0]->column,
				  "insert index must be Int, but got " + argTypes[0]->name);
			return mTypes.Error();
		}
		if (IsError(argTypes[1])) return mTypes.Error();
		if (!Coerce(call.args[1], elementType)) {
			Error(call.args[1]->line, call.args[1]->column,
				  "insert needs a " + elementType->name + ", but got " + argTypes[1]->name);
			return mTypes.Error();
		}
		return mTypes.ArrayOf(elementType);
	}
	if (name == "remove") {
		if (!want(1)) return mTypes.Error();
		if (argTypes[0] != mTypes.Int()) {
			Error(call.args[0]->line, call.args[0]->column,
				  "remove index must be Int, but got " + argTypes[0]->name);
			return mTypes.Error();
		}
		return mTypes.ArrayOf(elementType);
	}
	if (name == "resize") {
		if (!want(1)) return mTypes.Error();
		if (argTypes[0] != mTypes.Int()) {
			Error(call.args[0]->line, call.args[0]->column,
				  "resize needs an Int, but got " + argTypes[0]->name);
			return mTypes.Error();
		}
		return mTypes.ArrayOf(elementType);
	}
	if (name == "concat") {
		if (!want(1)) return mTypes.Error();
		const Type* arg = argTypes[0];
		const Type* wantArr = mTypes.ArrayOf(elementType);
		if (arg != wantArr) {
			Error(call.args[0]->line, call.args[0]->column,
				  "concat needs a " + wantArr->name + ", but got " + arg->name);
			return mTypes.Error();
		}
		return wantArr;
	}
	if (name == "contains" || name == "indexOf") {
		if (!want(1)) return mTypes.Error();
		if (IsError(argTypes[0])) return mTypes.Error();
		if (!CanCompare(elementType, call.elementEquals)) {
			Error(call.line, call.column,
				  "'" + name + "' needs elements that can be compared, but this array holds " + elementType->name);
			return mTypes.Error();
		}
		if (!Coerce(call.args[0], elementType)) {
			Error(call.args[0]->line, call.args[0]->column,
				  name + " needs a " + elementType->name + ", but got " + argTypes[0]->name);
			return mTypes.Error();
		}
		return name == "contains" ? mTypes.Bool() : mTypes.Int();
	}
	if (name == "clone" || name == "reverse" || name == "clear") {
		if (!want(0)) return mTypes.Error();
		return mTypes.ArrayOf(elementType);
	}
	if (name == "isEmpty") {
		if (!want(0)) return mTypes.Error();
		return mTypes.Bool();
	}
	if (name == "sort") {
		if (!want(0)) return mTypes.Error();
		if (elementType != mTypes.Int() && elementType != mTypes.Float() && elementType != mTypes.String()) {
			Error(call.line, call.column,
				  "sort only works on Int[], Float[] and String[], but this holds " + elementType->name);
			return mTypes.Error();
		}
		return mTypes.ArrayOf(elementType);
	}
	if (name == "slice") {
		if (n != 1 && n != 2) {
			Error(call.line, call.column,
				  "array method 'slice' takes 1 or 2 argument(s), but got " + std::to_string(n));
			return mTypes.Error();
		}
		for (std::size_t i = 0; i < n; i++) {
			if (argTypes[i] != mTypes.Int()) {
				Error(call.args[i]->line, call.args[i]->column,
					  "slice needs an Int, but got " + argTypes[i]->name);
				return mTypes.Error();
			}
		}
		return mTypes.ArrayOf(elementType);
	}
	if (name == "join") {
		if (!want(1)) return mTypes.Error();
		if (elementType != mTypes.String()) {
			Error(call.line, call.column,
				  "join only works on String[], but this holds " + elementType->name);
			return mTypes.Error();
		}
		if (argTypes[0] != mTypes.String()) {
			Error(call.args[0]->line, call.args[0]->column,
				  "join needs a String separator, but got " + argTypes[0]->name);
			return mTypes.Error();
		}
		return mTypes.String();
	}
	Error(call.line, call.column, "arrays have no method '" + name + "'");
	return mTypes.Error();
}

const Type* SemanticAnalyzer::CheckStringMethod(
	CallExpr& call,
	const std::vector<const Type*>& argTypes,
	bool argsOk)
{
	auto* member = dynamic_cast<MemberExpr*>(call.callee.get());
	call.stringMethod = member ? member->name : "";
	const std::string& name = call.stringMethod;
	const std::size_t n = argTypes.size();

	const Type* text = mTypes.String();
	const Type* number = mTypes.Int();

	std::vector<const Type*> wanted;
	const Type* result = nullptr;

	if (name == "length")
		result = number;
	else if (name == "trim" || name == "toUpper" || name == "toLower")
		result = text;
	else if (name == "contains" || name == "startsWith" || name == "endsWith") {
		wanted = { text };
		result = mTypes.Bool();
	}
	else if (name == "indexOf") {
		wanted = { text };
		result = number;
	}
	else if (name == "substring") {
		wanted = { number };
		if (n == 2) wanted.push_back(number);
		result = text;
	}
	else if (name == "split") {
		wanted = { text };
		result = mTypes.ArrayOf(text);
	}
	else if (name == "replace") {
		wanted = { text, text };
		result = text;
	}
	else {
		Error(call.line, call.column, "String has no method '" + name + "'");
		return mTypes.Error();
	}

	if (!argsOk) return mTypes.Error();

	if (n != wanted.size()) {
		Error(call.line, call.column,
			  "String method '" + name + "' takes " + std::to_string(wanted.size())
			  + " argument(s), but got " + std::to_string(n));
		return mTypes.Error();
	}

	for (std::size_t i = 0; i < n; i++) {
		if (argTypes[i] != wanted[i]) {
			Error(call.args[i]->line, call.args[i]->column,
				  name + " needs a " + wanted[i]->name + ", but got " + argTypes[i]->name);
			return mTypes.Error();
		}
	}
	return result;
}

const Type* SemanticAnalyzer::CheckBuiltin(
	CallExpr& call,
	const std::string& name,
	const std::vector<const Type*>& argTypes,
	bool argsOk,
	bool hasOwn) {

	if (!argsOk) return mTypes.Error();

	const bool isCopy = name == "copy";
	const bool fits = argTypes.size() == 1 && (isCopy
											   ? argTypes[0]->kind == TypeKind::Array
											   : argTypes[0] == mTypes.String());

	if (!fits) {
		if (hasOwn)
			return nullptr;

		Error(call.line, call.column,
			  "'" + name + "' takes one " + (isCopy ? std::string("array") : std::string("String"))
			  + ", but got (" + TypeList(argTypes) + ")");
		return mTypes.Error();
	}

	call.builtin = name;
	if (isCopy)
		return argTypes[0];

	return mTypes.NullableOf(name == "tryParseInt" ? mTypes.Int() : mTypes.Float());
}

bool SemanticAnalyzer::CanCompare(const Type* type, const FunctionSymbol*& equals)
{
	equals = nullptr;
	const Type* plain = type->kind == TypeKind::Nullable ? type->GetUnderlying() : type;

	if (plain == mTypes.Int() || plain == mTypes.Float() ||
		plain == mTypes.Bool() || plain == mTypes.String())
		return true;

	if (type->kind == TypeKind::Class || type->kind == TypeKind::Struct) {
		const FunctionSymbol* found = FindOperator("operator==", { type, type });
		if (found && found->returnType == mTypes.Bool())
			equals = found;
		return equals != nullptr || type->kind == TypeKind::Class;
	}
	return false;
}

bool SemanticAnalyzer::TextConverter(const Type* type, const FunctionSymbol*& converter)
{
	while (type->kind == TypeKind::Array || type->kind == TypeKind::Nullable)
		type = type->element;

	if (type == mTypes.Int() || type == mTypes.Float() ||
		type == mTypes.Bool() || type == mTypes.String())
		return true;

	if (!type->IsUserType())
		return false;

	if (HasMessageField(type))
		return true;

	std::vector<const FunctionSymbol*> pool = VisibleFunctions("toString", "");
	ResolveResult result = ResolveCall(pool, { type });
	if (result.status != ResolveStatus::Found || result.function->returnType != mTypes.String())
		return false;

	converter = result.function;
	return true;
}

bool SemanticAnalyzer::HasMessageField(const Type* type) const
{
		for (const FieldInfo& field : type->fields) {
				if (field.name == "message" && field.type == mTypes.String())
						return true;
		}
		return false;
}

const Type* SemanticAnalyzer::CheckIndex(IndexExpr& index)
{
	const Type* objectType = CheckExpr(index.object);
	const Type* indexType = CheckExpr(index.index);
	if (IsError(objectType) || IsError(indexType)) return mTypes.Error();

	if (objectType->kind == TypeKind::Array) {
		if (indexType != mTypes.Int()) {
			Error(index.index->line, index.index->column,
				  "an array index must be Int, but this is " + indexType->name);
		}
		return objectType->element;
	}

	if (objectType == mTypes.String()) {
		if (indexType != mTypes.Int()) {
			Error(index.index->line, index.index->column,
				  "a String index must be Int, but this is " + indexType->name);
		}
		return mTypes.String();
	}

	if (objectType->IsUserType()) {
		const FunctionSymbol* function = FindOperator("operator[]", { objectType, indexType });
		if (function) {
			Coerce(index.object, function->params[0]);
			Coerce(index.index, function->params[1]);
			index.userOperator = function;
			return function->returnType;
		}
		Error(index.line, index.column,
			  "'" + objectType->name + "' has no operator[]; you can add: fn operator[](v: "
			  + objectType->name + ", i: Int) -> ...");
		return mTypes.Error();
	}

	Error(index.line, index.column, "a value of type " + objectType->name + " cannot be indexed");
	return mTypes.Error();
}

const Type* SemanticAnalyzer::CheckArray(ArrayExpr& array, const Type* expected)
{
	if (expected && expected->kind == TypeKind::Array) {
		for (auto& element : array.elements) {
			const Type* type = CheckExpr(element, expected->element);
			if (IsError(type)) continue;

			if (!Coerce(element, expected->element)) {
				Error(element->line, element->column,
					  "an array of " + expected->element->name + " cannot hold a value of type " + type->name
					  + ConversionHint(type, expected->element));
			}
		}
		return expected;
	}

	if (array.elements.empty()) {
		Error(array.line, array.column,
			  "cannot infer the element type of []; write the type: var a: Int[] = [];");
		return mTypes.Error();
	}

	const Type* elementType = nullptr;
	bool bad = false;

	for (auto& element : array.elements) {
		const Type* type = CheckExpr(element);
		if (IsError(type)) {
			bad = true;
			continue;
		}
		if (type == mTypes.Void()) {
			Error(element->line, element->column, "a Void value can't be an array element");
			bad = true;
			continue;
		}

		if (!elementType)
			elementType = type;
		else if (type == elementType)
			continue;
		else if (type->IsNumeric() && elementType->IsNumeric())
			elementType = mTypes.Float();
		else if (type->kind == TypeKind::Nullable && elementType->kind == TypeKind::Nullable &&
				 type->GetUnderlying() == elementType->GetUnderlying()) {
			continue;
		}
		else {
			Error(element->line, element->column,
				  "array elements must all have the same type: expected " + elementType->name
				  + ", but this is " + type->name);
			bad = true;
		}
	}

	if (bad || !elementType) return mTypes.Error();

	for (auto& element : array.elements)
		Coerce(element, elementType);

	return mTypes.ArrayOf(elementType);
}

const Type* SemanticAnalyzer::TryEnumValue(ExpressionPointer& slot, MemberExpr& member)
{
        auto* ident = dynamic_cast<IdentExpr*>(member.object.get());
        if (!ident || Current().Lookup(ident->name))
                return nullptr;

        const Type* asEnum = mTypes.Find(ident->name);
        if (!asEnum || asEnum->kind != TypeKind::Enum)
                return nullptr;

        for (const EnumInfo& info : asEnum->enumValues) {
                if (info.name == member.name) {
                        auto value = std::make_unique<EnumValueExpr>(
                                asEnum->name, member.name, info.value, member.line, member.column);
                        value->type = asEnum;
                        slot = std::move(value);
                        return asEnum;
                }
        }

        std::vector<std::string> options;
        for (const EnumInfo& info : asEnum->enumValues)
                options.push_back(info.name);
        Error(member.line, member.column,
                  "Enum '" + asEnum->name + "' has no value '" + member.name + "'"
                  + DidYouMean(member.name, options));
        return mTypes.Error();
}

const Type* SemanticAnalyzer::CheckMember(MemberExpr& member)
{
	auto* left = dynamic_cast<IdentExpr*>(member.object.get());
	if (left && !Current().Lookup(left->name) && KnownLibrary(left->name)) {
		if (!mImported.contains(left->name)) {
			Error(left->line, left->column,
				  "library '" + left->name + "' is not imported; add: import \"" + left->name + "\";");
			return mTypes.Error();
		}

		const NativeConstant* constant = mNatives.FindConstant(left->name, member.name);
		if (constant) {
			member.constant = constant;
			member.isLibraryAccess = true;
			return constant->type;
		}

		if (!mNatives.FindByLibrary(left->name, member.name).empty())
			Error(member.line, member.column,
				  "'" + member.name + "' is a function; call it like " + left->name + "." + member.name + "(...)");
		else {
			std::vector<std::string> options;
			for (const NativeConstant& c : mNatives.Constants())
				if (c.library == left->name) options.push_back(c.name);
			Error(member.line, member.column,
				  "library '" + left->name + "' has no constant '" + member.name + "'" + DidYouMean(member.name, options));
		}
		return mTypes.Error();
	}

	const Type* objectType = CheckExpr(member.object);
	if (IsError(objectType)) return mTypes.Error();

	if (objectType->kind == TypeKind::Nullable) {
		Error(member.line, member.column,
			  "cannot access member '" + member.name + "' on nullable type '" + objectType->name
			  + "'; use '?.' for null-safe access or handle null first");
		return mTypes.Error();
	}

	if (objectType->kind == TypeKind::Array) {
		if (member.name == "length") {
			member.fieldIndex = -2;
			return mTypes.Int();
		}
		Error(member.line, member.column,
			  "arrays only have a 'length' property; '" + member.name
			  + "' is not one (use push/pop/insert/remove/resize/concat as methods)");
		return mTypes.Error();
	}

	if (objectType == mTypes.String()) {
		if (member.name == "length") {
			member.fieldIndex = -2;
			return mTypes.Int();
		}
		Error(member.line, member.column,
			  "String only has a 'length' property; '" + member.name + "' is not one");
		return mTypes.Error();
	}

	if (objectType->IsUserType()) {
		for (std::size_t i = 0; i < objectType->fields.size(); i++) {
			const FieldInfo& field = objectType->fields[i];
			if (field.name != member.name) continue;

			if (field.isPrivate && mCurrentType != objectType) {
				Error(member.line, member.column,
					  "field '" + member.name + "' of '" + objectType->name + "' is private");
				return mTypes.Error();
			}
			member.fieldIndex = static_cast<int>(i);
			return field.type;
		}

		std::vector<std::string> options;
		for (const FieldInfo& field : objectType->fields) options.push_back(field.name);
		Error(member.line, member.column,
			  "'" + objectType->name + "' has no field '" + member.name + "'" + DidYouMean(member.name, options));
		return mTypes.Error();
	}

	Error(member.line, member.column, "a value of type " + objectType->name + " has no members");
	return mTypes.Error();
}

const Type* SemanticAnalyzer::CheckCast(CastExpr& cast)
{
	const Type* target = ResolveType(cast.typeName, cast.line, cast.column, false);
	const Type* source = CheckExpr(cast.expr);
	if (IsError(target) || IsError(source)) return mTypes.Error();

	if (source == target) return target;

	if (target->kind == TypeKind::Nullable) {
		const Type* underlying = target->GetUnderlying();
		if (source == underlying) return target;
		if (source == mTypes.Null()) return target;
		if (source->kind == TypeKind::Nullable && source->GetUnderlying() == underlying) return target;
		if (source->IsNumeric() && underlying->IsNumeric()) return target;
	}

	if (source->kind == TypeKind::Nullable && target == source->GetUnderlying()) {
		return target;
	}

	if (source == target) return target;
	if (source->IsNumeric() && target->IsNumeric()) return target;

        if (source->kind == TypeKind::Enum && target == mTypes.Int()) return target;
        if (source == mTypes.Int() && target->kind == TypeKind::Enum) return target;
        if (source->kind == TypeKind::Enum && target->kind == TypeKind::Enum) return target;

	std::string message = "cannot cast " + source->name + " to " + target->name;
	if (source == mTypes.String() && target->IsNumeric())
		message += "; use parseInt(...) or parseFloat(...) to read a number from text";
	else if (target == mTypes.String())
		message += "; use \"${x}\" or toString(x) to turn it into text";
	else if (source == mTypes.Bool() || target == mTypes.Bool())
		message += "; Bool never converts to or from numbers";
        else if (source->kind == TypeKind::Enum)
                message += "; an enum converts with 'as Int', and back with 'as <Enum>'";
        else if (target->kind == TypeKind::Enum)
                message += "; an enum is built from an Int with 'as <Enum>'";

	Error(cast.line, cast.column, message);
	return mTypes.Error();
}

const Type* SemanticAnalyzer::CheckInterpolated(InterpolatedExpr& interp)
{
	interp.converters.assign(interp.exprs.size(), nullptr);

	for (std::size_t i = 0; i < interp.exprs.size(); i++) {
		const Type* type = CheckExpr(interp.exprs[i]);
		if (IsError(type)) continue;

		const Type* plain = type->kind == TypeKind::Nullable ? type->GetUnderlying() : type;
		if (plain->kind == TypeKind::Array) {
			if (!TextConverter(type, interp.converters[i])) {
				Error(interp.exprs[i]->line, interp.exprs[i]->column,
					  "'" + type->name + "' can't go inside a string; its elements need a toString");
			}
			continue;
		}

                if (plain->kind == TypeKind::Enum)
                        continue;

		if (type == mTypes.Int() || type == mTypes.Float() ||
			type == mTypes.Bool() || type == mTypes.String())
			continue;

		if (type->kind == TypeKind::Nullable) {
			const Type* underlying = type->GetUnderlying();
			if (underlying == mTypes.Int() || underlying == mTypes.Float() ||
				underlying == mTypes.Bool() || underlying == mTypes.String())
				continue;

			if (underlying->IsUserType()) {
								if (HasMessageField(underlying))
										continue;

				std::vector<const FunctionSymbol*> pool = VisibleFunctions("toString", "");
				ResolveResult result = ResolveCall(pool, { underlying });
				if (result.status == ResolveStatus::Found && result.function->returnType == mTypes.String()) {
					interp.converters[i] = result.function;
					continue;
				}
				Expression& inner = *interp.exprs[i];
				Error(inner.line, inner.column,
					  "'" + type->name + "' can't go inside a string yet; write: fn toString(x: "
					  + underlying->name + ") -> String");
				continue;
			}
		}

		Expression& inner = *interp.exprs[i];

		if (type == mTypes.Void()) {
			Error(inner.line, inner.column, "a Void value can't go inside a string");
			continue;
		}

		if (type->IsUserType()) {
						if (HasMessageField(type))
								continue;

			std::vector<const FunctionSymbol*> pool = VisibleFunctions("toString", "");
			ResolveResult result = ResolveCall(pool, { type });
			if (result.status == ResolveStatus::Found && result.function->returnType == mTypes.String()) {
				interp.converters[i] = result.function;
				continue;
			}
			Error(inner.line, inner.column,
				  "'" + type->name + "' can't go inside a string yet; write: fn toString(x: "
				  + type->name + ") -> String");
			continue;
		}

		Error(inner.line, inner.column,
			  "a value of type " + type->name + " can't go inside a string directly");
	}
	return mTypes.String();
}

const Type* SemanticAnalyzer::CheckTernary(TernaryExpr& ternary)
{
	const Type* cond_type = CheckExpr(ternary.condition);
	if (IsError(cond_type)) return mTypes.Error();

	if (cond_type != mTypes.Bool()) {
		Error(ternary.condition->line, ternary.condition->column,
			  "ternary condition must be Bool, but this is " + cond_type->name);
		return mTypes.Error();
	}

	const Type* then_type = CheckExpr(ternary.then_expr);
	if (IsError(then_type)) return mTypes.Error();

	const Type* else_type = CheckExpr(ternary.else_expr);
	if (IsError(else_type)) return mTypes.Error();

	if (then_type == else_type) return then_type;

	if (then_type->kind == TypeKind::Nullable && else_type == then_type->GetUnderlying()) {
		auto cast = std::make_unique<CastExpr>(std::move(ternary.else_expr), then_type->name, ternary.else_expr->line, ternary.else_expr->column);
		cast->type = then_type;
		cast->isImplicit = true;
		ternary.else_expr = std::move(cast);
		return then_type;
	}
	if (else_type->kind == TypeKind::Nullable && then_type == else_type->GetUnderlying()) {
		auto cast = std::make_unique<CastExpr>(std::move(ternary.then_expr), else_type->name, ternary.then_expr->line, ternary.then_expr->column);
		cast->type = else_type;
		cast->isImplicit = true;
		ternary.then_expr = std::move(cast);
		return else_type;
	}

	if (then_type == mTypes.Null() && else_type->kind == TypeKind::Nullable) {
		auto cast = std::make_unique<CastExpr>(std::move(ternary.then_expr), else_type->name, ternary.then_expr->line, ternary.then_expr->column);
		cast->type = else_type;
		cast->isImplicit = true;
		ternary.then_expr = std::move(cast);
		return else_type;
	}
	if (else_type == mTypes.Null() && then_type->kind == TypeKind::Nullable) {
		auto cast = std::make_unique<CastExpr>(std::move(ternary.else_expr), then_type->name, ternary.else_expr->line, ternary.else_expr->column);
		cast->type = then_type;
		cast->isImplicit = true;
		ternary.else_expr = std::move(cast);
		return then_type;
	}

	if (then_type == mTypes.Null() || else_type == mTypes.Null()) {
		const Type* other = (then_type == mTypes.Null()) ? else_type : then_type;
		const Type* wrapped = mTypes.NullableOf(other);
		Coerce(ternary.then_expr, wrapped);
		Coerce(ternary.else_expr, wrapped);
		return wrapped;
	}

	if (then_type == mTypes.Int() && else_type == mTypes.Float()) {
		Widen(ternary.then_expr);
		return mTypes.Float();
	}
	if (then_type == mTypes.Float() && else_type == mTypes.Int()) {
		Widen(ternary.else_expr);
		return mTypes.Float();
	}

	Error(ternary.then_expr->line, ternary.then_expr->column,
		  "ternary branches have incompatible types: " + then_type->name + " and " + else_type->name);
	return mTypes.Error();
}

const Type* SemanticAnalyzer::CheckNullCoalesce(NullCoalesceExpr& nc)
{
	const Type* leftType = CheckExpr(nc.left);
	if (IsError(leftType)) return mTypes.Error();

	const Type* rightType = CheckExpr(nc.right, leftType);
	if (IsError(rightType)) return mTypes.Error();

	if (leftType->kind == TypeKind::Nullable && rightType == leftType->GetUnderlying()) {
		return rightType;
	}
	if (leftType->kind == TypeKind::Nullable && rightType->kind == TypeKind::Nullable &&
		leftType->GetUnderlying() == rightType->GetUnderlying()) {
		return leftType;
	}
	if (leftType->kind == TypeKind::Nullable && rightType->kind == TypeKind::Nullable) {
		Error(nc.left->line, nc.left->column,
			  "null coalescing branches have incompatible nullable types: " + leftType->name + " and " + rightType->name);
		return mTypes.Error();
	}

	if (rightType->kind == TypeKind::Nullable && leftType == rightType->GetUnderlying()) {
		Coerce(nc.left, rightType);
		return rightType;
	}
	if (rightType->kind == TypeKind::Nullable) {
		Error(nc.left->line, nc.left->column,
			  "null coalescing branches have incompatible types: " + leftType->name + " and " + rightType->name);
		return mTypes.Error();
	}

	if (leftType == mTypes.Null()) {
		return rightType;
	}

	if (rightType == mTypes.Null()) {
		if (leftType->kind == TypeKind::Nullable) {
			Coerce(nc.right, leftType);
			return leftType;
		}
		const Type* wrapped = mTypes.NullableOf(leftType);
		Coerce(nc.left, wrapped);
		Coerce(nc.right, wrapped);
		return wrapped;
	}

	if (leftType == rightType) return leftType;

	if (Coerce(nc.right, leftType)) return leftType;
	if (Coerce(nc.left, rightType)) return rightType;

	Error(nc.left->line, nc.left->column,
		  "null coalescing branches have incompatible types: " + leftType->name + " and " + rightType->name);
	return mTypes.Error();
}

const Type* SemanticAnalyzer::CheckNullAwareMember(NullAwareMemberExpr& nam)
{
	const Type* objectType = CheckExpr(nam.object);
	if (IsError(objectType)) return mTypes.Error();

	bool isNullableObject = false;
	const Type* actualObjectType = objectType;

	if (objectType->kind == TypeKind::Nullable) {
		isNullableObject = true;
		actualObjectType = objectType->GetUnderlying();
	}

	if (actualObjectType == mTypes.Null()) {
		return mTypes.Null();
	}

	(void)actualObjectType->fields.size();
	if (actualObjectType == mTypes.String() && nam.name == "length") {
		nam.fieldIndex = -2;
		return isNullableObject ? mTypes.NullableOf(mTypes.Int()) : mTypes.Int();
	}
	if (actualObjectType->kind == TypeKind::Array) {
		if (nam.name == "length") {
			nam.fieldIndex = -2;
			return isNullableObject ? mTypes.NullableOf(mTypes.Int()) : mTypes.Int();
		}
		Error(nam.line, nam.column,
			  "arrays only have a 'length' property; '" + nam.name
			  + "' is not one (use push/pop/insert/remove/resize/concat as methods)");
		return mTypes.Error();
	}

	if (actualObjectType->IsUserType()) {
		for (std::size_t i = 0; i < actualObjectType->fields.size(); i++) {
			const FieldInfo& field = actualObjectType->fields[i];
			if (field.name != nam.name) continue;

			if (field.isPrivate && mCurrentType != actualObjectType) {
				Error(nam.line, nam.column,
					  "field '" + nam.name + "' of '" + actualObjectType->name + "' is private");
				return mTypes.Error();
			}
			nam.fieldIndex = static_cast<int>(i);
			const Type* fieldType = field.type;
			if (isNullableObject && fieldType->kind != TypeKind::Nullable) {
				return mTypes.NullableOf(fieldType);
			}
			return fieldType;
		}

		std::vector<std::string> options;
		for (const FieldInfo& field : actualObjectType->fields) options.push_back(field.name);
		Error(nam.line, nam.column,
			  "'" + actualObjectType->name + "' has no field '" + nam.name + "'" + DidYouMean(nam.name, options));
		return mTypes.Error();
	}

	Error(nam.line, nam.column, "a value of type " + actualObjectType->name + " has no members");
	return mTypes.Error();
}

const Type* SemanticAnalyzer::CheckEnumValue(EnumValueExpr& value)
{
        const Type* type = ResolveType(value.typeName, value.line, value.column, false);
        if (IsError(type)) return mTypes.Error();
        if (type->kind != TypeKind::Enum) {
                Error(value.line, value.column,
                          "'" + value.typeName + "' is not an enum, so it has no values");
                return mTypes.Error();
        }
        for (const EnumInfo& info : type->enumValues) {
                if (info.name == value.member)
                        return type;
        }
        std::vector<std::string> options;
        for (const EnumInfo& info : type->enumValues)
                options.push_back(info.name);
        Error(value.line, value.column,
                  "Enum '" + type->name + "' has no value '" + value.member + "'"
                  + DidYouMean(value.member, options));
        return mTypes.Error();
}

const Type* SemanticAnalyzer::CheckStructLiteral(StructLiteralExpr& sl)
{
	const Type* structType = ResolveType(sl.typeName, sl.line, sl.column, false);
	if (IsError(structType)) return mTypes.Error();

	if (!structType->IsUserType()) {
		Error(sl.line, sl.column, "'" + sl.typeName + "' is not a Struct or Class");
		return mTypes.Error();
	}

	if (structType->kind != TypeKind::Struct && structType->kind != TypeKind::Class) {
		Error(sl.line, sl.column, "named initialization only works for structs and classes");
		return mTypes.Error();
	}

	std::set<std::string> seenFields;
	for (NamedFieldInit& field : sl.fields) {
		if (!seenFields.insert(field.name).second) {
			Error(field.line, field.column, "duplicate field '" + field.name + "' in Struct initialization");
			return mTypes.Error();
		}

		bool found = false;
		for (std::size_t i = 0; i < structType->fields.size(); i++) {
			const FieldInfo& structField = structType->fields[i];
			if (structField.name == field.name) {
				found = true;
				const Type* fieldType = structField.type;
				const Type* valueType = CheckExpr(field.value, fieldType);
				if (IsError(valueType)) continue;

				if (!Coerce(field.value, fieldType)) {
					Error(field.value->line, field.value->column,
						  "field '" + field.name + "' of '" + structType->name + "' is " + fieldType->name
						  + ", but this value is " + valueType->name + ConversionHint(valueType, fieldType));
				}
				break;
			}
		}
		if (!found) {
			std::vector<std::string> options;
			for (const FieldInfo& f : structType->fields) options.push_back(f.name);
			Error(field.line, field.column,
				  "'" + structType->name + "' has no field '" + field.name + "'" + DidYouMean(field.name, options));
			return mTypes.Error();
		}
	}

	for (const FieldInfo& field : structType->fields) {
		bool provided = false;
		for (const NamedFieldInit& f : sl.fields) {
			if (f.name == field.name) {
				provided = true;
				break;
			}
		}
		if (!provided && field.type->kind != TypeKind::Nullable) {
			if (structType->kind == TypeKind::Class) {
				Error(sl.line, sl.column,
					  "missing required field '" + field.name + "' in Struct initialization");
				return mTypes.Error();
			}
		}
	}

	return structType;
}

bool SemanticAnalyzer::Coerce(ExpressionPointer& slot, const Type* wanted)
{
	const Type* have = slot->type;
	if (have == wanted) return true;

	auto implicitCast = [&](const Type* target) {
		const int line = slot->line;
		const int column = slot->column;
		auto cast = std::make_unique<CastExpr>(std::move(slot), target->name, line, column);
		cast->type = target;
		cast->isImplicit = true;
		slot = std::move(cast);
	};

	if (wanted->kind == TypeKind::Nullable) {
		const Type* underlying = wanted->GetUnderlying();

		if (have == mTypes.Null() || have == underlying) {
			implicitCast(wanted);
			return true;
		}
		if (have == mTypes.Int() && underlying == mTypes.Float()) {
			Widen(slot);
			implicitCast(wanted);
			return true;
		}
		return false;
	}

	if (have == mTypes.Null()) {
		return false;
	}
	if (have->kind == TypeKind::Nullable) {
		return false;
	}

	if (have == mTypes.Int() && wanted == mTypes.Float()) {
		Widen(slot);
		return true;
	}
	return false;
}

void SemanticAnalyzer::Widen(ExpressionPointer& slot)
{
	const int line = slot->line;
	const int column = slot->column;

	auto cast = std::make_unique<CastExpr>(std::move(slot), "Float", line, column);
	cast->type = mTypes.Float();
	cast->isImplicit = true;
	slot = std::move(cast);
}
const Type* SemanticAnalyzer::CheckRefVariable(VarDeclStatement& decl, const Type* declared)
{
	Expression* target = decl.init.get();
	bool place = dynamic_cast<IdentExpr*>(target) != nullptr
		|| dynamic_cast<MemberExpr*>(target) != nullptr
		|| dynamic_cast<IndexExpr*>(target) != nullptr;
	if (!place) {
		Error(decl.line, decl.column,
			"reference '" + decl.name + "' needs a variable to point at, not a value; write ref "
			+ decl.name + " = someVariable;");
		if (decl.init) CheckExpr(decl.init);
		decl.resolvedType = mTypes.Error();
		Symbol broken{ SymbolKind::Variable, decl.name, mTypes.Error(), true, decl.line, decl.column, mNextSymbolId++ };
		broken.isRef = true;
		Current().Declare(broken);
		decl.symbolId = broken.id;
		return mTypes.Error();
	}

	const Type* type = CheckExpr(decl.init);
	if (IsError(type)) {
		decl.resolvedType = mTypes.Error();
		Symbol broken{ SymbolKind::Variable, decl.name, mTypes.Error(), true, decl.line, decl.column, mNextSymbolId++ };
		broken.isRef = true;
		Current().Declare(broken);
		decl.symbolId = broken.id;
		return mTypes.Error();
	}

	bool mutableTarget = true;
	if (auto* ident = dynamic_cast<IdentExpr*>(target)) {
		const Symbol* symbol = Current().Lookup(ident->name);
		if (symbol) mutableTarget = symbol->isMutable || symbol->isRef;
	}
	else if (auto* member = dynamic_cast<MemberExpr*>(target)) {
		const Type* owner = member->object ? member->object->type : nullptr;
		if (owner && owner->kind == TypeKind::Nullable) owner = owner->GetUnderlying();
		if (owner && owner->IsUserType() && member->fieldIndex >= 0
			&& member->fieldIndex < static_cast<int>(owner->fields.size()))
			mutableTarget = owner->fields[member->fieldIndex].isMutable;
	}

	if (!mutableTarget || ThroughLetObject(*target) || InLetArray(*target)) {
		Error(decl.line, decl.column,
			"cannot bind reference '" + decl.name + "' to an immutable variable; it was declared with 'let'");
	}

	if (declared && !IsError(declared) && declared != type) {
		Error(decl.line, decl.column,
			"reference '" + decl.name + "' is " + declared->name + ", but the variable it points at is " + type->name);
	}

	decl.resolvedType = type;
	Symbol symbol{ SymbolKind::Variable, decl.name, type, true, decl.line, decl.column, mNextSymbolId++ };
	symbol.isRef = true;
	if (!Current().Declare(symbol)) {
		const Symbol* first = Current().LookupLocal(decl.name);
		Error(decl.line, decl.column,
			"'" + decl.name + "' is already declared in this scope (line " + std::to_string(first->line) + ")");
	}
	decl.symbolId = symbol.id;
	mAssigned.insert(symbol.id);
	return type;
}

const Symbol* SemanticAnalyzer::RefReceiver(const Expression& expr, const std::string& method)
{
	auto* member = dynamic_cast<const MemberExpr*>(&expr);
	if (!member || member->name != method) return nullptr;
	auto* ident = dynamic_cast<const IdentExpr*>(member->object.get());
	if (!ident) return nullptr;
	const Symbol* symbol = Current().Lookup(ident->name);
	return symbol && symbol->isRef ? symbol : nullptr;
}

bool SemanticAnalyzer::CheckStorage(ExpressionPointer& slot)
{
	if (auto* cast = dynamic_cast<CastExpr*>(slot.get()); cast && cast->isImplicit) {
		ExpressionPointer inner = std::move(cast->expr);
		slot = std::move(inner);
	}

	bool storage = false;
	if (auto* ident = dynamic_cast<IdentExpr*>(slot.get()))
		storage = ident->symbolId >= 0 && !ident->constant && !ident->function;
	else if (auto* member = dynamic_cast<MemberExpr*>(slot.get())) {
		const Type* owner = member->object ? member->object->type : nullptr;
		storage = !member->constant && member->fieldIndex >= 0 && owner && owner->IsUserType();
	}
	else if (auto* index = dynamic_cast<IndexExpr*>(slot.get()))
		storage = !index->userOperator && index->object && index->object->type
			&& index->object->type->kind == TypeKind::Array;

	if (!storage)
		Error(slot->line, slot->column, "a variable, field or array element is needed here, not a value");
	return storage;
}

bool SemanticAnalyzer::ThroughLetObject(const Expression& place)
{
	const Expression* walk = &place;
	bool throughField = false;
	while (walk) {
		if (auto* member = dynamic_cast<const MemberExpr*>(walk)) {
			throughField = true;
			walk = member->object.get();
		}
		else if (auto* index = dynamic_cast<const IndexExpr*>(walk)) walk = index->object.get();
		else if (auto* cast = dynamic_cast<const CastExpr*>(walk)) walk = cast->expr.get();
		else break;
	}
	auto* root = dynamic_cast<const IdentExpr*>(walk);
	if (!throughField || !root) return false;

	const Symbol* owner = Current().Lookup(root->name);
	const Type* type = owner ? owner->type : nullptr;
	if (type && type->kind == TypeKind::Nullable) type = type->GetUnderlying();
	return owner && !owner->isMutable && type && type->IsUserType();
}

bool SemanticAnalyzer::InLetArray(const Expression& place)
{
	const Expression* holder = nullptr;
	if (auto* member = dynamic_cast<const MemberExpr*>(&place))
		holder = member->object.get();
	else if (auto* index = dynamic_cast<const IndexExpr*>(&place))
		holder = index->object.get();
	return !FrozenArray(holder).empty();
}

bool SemanticAnalyzer::IsWritablePlace(const Expression& place)
{
	if (auto* ident = dynamic_cast<const IdentExpr*>(&place)) {
		const Symbol* symbol = Current().Lookup(ident->name);
		return !symbol || symbol->isMutable || symbol->isRef;
	}

	const Expression* holder = nullptr;
	if (auto* member = dynamic_cast<const MemberExpr*>(&place)) {
		const Type* owner = member->object->type;
		if (!owner->fields[member->fieldIndex].isMutable) return false;
		holder = member->object.get();
	}
	else if (auto* index = dynamic_cast<const IndexExpr*>(&place))
		holder = index->object.get();

	if (ThroughLetObject(place)) return false;

	return FrozenArray(holder).empty();
}

void SemanticAnalyzer::CheckRebind(
	IdentExpr& ref, ExpressionPointer& target, int line, int column, const std::string& op)
{
	const Symbol* symbol = Current().Lookup(ref.name);
	const Type* wanted = symbol->type;
	const bool global = symbol->kind == SymbolKind::Global;
	const int id = symbol->id;

	if (!CheckStorage(target)) return;

	const Expression* root = target.get();
	while (root) {
		if (auto* member = dynamic_cast<const MemberExpr*>(root)) root = member->object.get();
		else if (auto* index = dynamic_cast<const IndexExpr*>(root)) root = index->object.get();
		else if (auto* cast = dynamic_cast<const CastExpr*>(root)) root = cast->expr.get();
		else break;
	}
	auto* rootIdent = dynamic_cast<const IdentExpr*>(root);

	if (!IsWritablePlace(*target)) {
		Error(line, column, "'" + op + "' can't point reference '" + ref.name
			+ "' at something immutable; it was declared with 'let'");
		return;
	}
	if (target->type != wanted) {
		Error(line, column, "reference '" + ref.name + "' is " + wanted->name
			+ ", but the new target is " + target->type->name);
		return;
	}
	if (global) {
		const Symbol* owner = rootIdent ? Current().Lookup(rootIdent->name) : nullptr;
		if (!owner || owner->kind != SymbolKind::Global) {
			Error(line, column, "global reference '" + ref.name + "' can only point at global data");
			return;
		}
	}
	mNarrowed.erase(id);
}

void SemanticAnalyzer::CheckPointAssign(AssignStatement& assign)
{
	mInAssignTarget = true;
	const Type* left = CheckExpr(assign.target);
	mInAssignTarget = false;
	const Type* right = CheckExpr(assign.value);
	if (IsError(left) || IsError(right)) return;

	auto* ident = dynamic_cast<IdentExpr*>(assign.target.get());
	const Symbol* symbol = ident ? Current().Lookup(ident->name) : nullptr;

	if (!mFunctions.FindByName("operator:=").empty()) {
		if (left->IsUserType() || right->IsUserType()) {
			if (const FunctionSymbol* function = FindOperator("operator:=", { left, right })) {
				if (symbol && symbol->kind == SymbolKind::Variable && !mAssigned.count(symbol->id))
					Error(assign.line, assign.column,
						"variable '" + ident->name + "' is used before being assigned a value");
				if (!IsWritablePlace(*assign.target))
					Error(assign.line, assign.column,
						"cannot assign to an immutable value; it was declared with 'let'");
				if (function->returnType != left)
					Error(assign.line, assign.column, "operator:= returns " + function->returnType->name
						+ ", but the left side is " + left->name);
				Coerce(assign.value, function->params[1]);
				assign.userOperator = function;
				if (symbol) mNarrowed.erase(symbol->id);
				return;
			}
		}
	}

	if (!symbol || !symbol->isRef) {
		Error(assign.line, assign.column,
			"':=' points a ref at another variable, and the left side is not a ref; use '=' to copy a value");
		return;
	}
	assign.rebind = true;
	CheckRebind(*ident, assign.value, assign.line, assign.column, ":=");
}

const Type* SemanticAnalyzer::CheckIdentity(BinaryExpr& binary, bool viaPointsTo)
{
	const bool negated = binary.op == "!=" || binary.op == "!==";

	const Type* left = CheckExpr(binary.left);
	const Type* right = CheckExpr(binary.right);
	if (IsError(left) || IsError(right)) return mTypes.Error();

	if (!viaPointsTo && (left->IsUserType() || right->IsUserType())) {
		if (const FunctionSymbol* function = FindOperator("operator===", { left, right })) {
			Coerce(binary.left, function->params[0]);
			Coerce(binary.right, function->params[1]);
			binary.userOperator = function;
			binary.negated = negated;
			return mTypes.Bool();
		}
	}

	const bool leftOk = CheckStorage(binary.left);
	const bool rightOk = CheckStorage(binary.right);
	if (!leftOk || !rightOk) return mTypes.Error();
	if (binary.left->type != binary.right->type) {
		Error(binary.line, binary.column, "'" + binary.op + "' compares variables of one type, but this is "
			+ binary.left->type->name + " and " + binary.right->type->name);
		return mTypes.Error();
	}
	binary.identity = true;
	binary.negated = negated;
	return mTypes.Bool();
}
