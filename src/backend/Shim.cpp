#include "Shim.h"
#include <map>
#include <set>
#include <sstream>
#include <llvm/IR/Function.h>

namespace {

	std::string CType(const Type* type, TypeTable& types, bool isParam)
	{
		if (type == types.Void())
			return "void";
		if (type == types.Int())
			return "long long";
		if (type == types.Float())
			return "double";
		if (type == types.Bool())
			return "bool";
		if (type == types.String())
			return isParam ? "const BlString*" : "BlString*";
		if (type->kind == TypeKind::Enum && type->isNative)
			return "long long";
		if (type->kind == TypeKind::Struct && type->isNative)
			return "Bl" + type->name + "*";
		return "";
	}

	std::string RefType(const Type* type, TypeTable& types)
	{
		if (type == types.String())
			return "BlString**";
		if (type->kind == TypeKind::Struct && type->isNative)
			return "Bl" + type->name + "*";
		return CType(type, types, true) + "*";
	}

	bool IsRefParam(const NativeFunction& native, std::size_t index)
	{
		return index < native.refs.size() && native.refs[index];
	}

	std::string CppName(const Type* type, TypeTable& types)
	{
		if (type == types.Int())
			return "long long";
		if (type == types.Float())
			return "double";
		if (type == types.Bool())
			return "bool";
		if (type == types.String())
			return "std::string";
		return "";
	}

	std::string BlSlotType(const Type* field, TypeTable& types)
	{
		if (field == types.Float())
			return "double";
		if (field == types.String())
			return "BlString*";
		return "long long";
	}

	bool IsNativeStruct(const Type* type)
	{
		return type->kind == TypeKind::Struct && type->isNative;
	}

	bool IsNativeEnum(const Type* type)
	{
		return type->kind == TypeKind::Enum && type->isNative;
	}

	std::string Trim(const std::string& text)
	{
		const std::size_t first = text.find_first_not_of(" \t");
		if (first == std::string::npos)
			return "";
		return text.substr(first, text.find_last_not_of(" \t") - first + 1);
	}

	void CollectHeaders(const std::string& list, std::set<std::string>& headers)
	{
		std::stringstream stream(list);
		std::string item;
		while (std::getline(stream, item, ';')) {
			item = Trim(item);
			if (!item.empty())
				headers.insert(item);
		}
	}

	void EmitSignature(
		std::ostringstream& out,
		const std::string& result,
		const std::string& mangledName,
		const std::vector<std::pair<std::string, std::string>>& params)
	{
		out << result << " " << mangledName << "(";
		for (std::size_t i = 0; i < params.size(); i++) {
			if (i > 0)
				out << ", ";
			out << params[i].first << " " << params[i].second;
		}
		out << ")";
	}

	void CollectMirrors(const Type* type, std::vector<const Type*>& order, std::set<const Type*>& seen)
	{
		if (!IsNativeStruct(type) || seen.count(type))
			return;
		seen.insert(type);
		order.push_back(type);
	}

	std::string EmitMirror(const Type* type, TypeTable& types)
	{
		std::ostringstream text;
		text << "struct Bl" << type->name << " {\n";
		for (const FieldInfo& field : type->fields)
			text << "\t" << BlSlotType(field.type, types) << " " << field.name << ";\n";
		text << "};\n";
		return text.str();
	}

	std::string BuildArgument(const Type* param, const std::string& name, TypeTable& types, bool isRef)
	{
		if (param == types.String())
			return isRef ? name + "v" : "ToStd(" + name + ")";
		if (IsNativeEnum(param))
			return "static_cast<" + param->name + ">(" + name + ")";
		if (IsNativeStruct(param))
			return name + "v";
		return isRef ? "*" + name : name;
	}

	std::string RefSetup(const Type* param, const std::string& name, TypeTable& types, bool isRef)
	{
		if (!isRef || IsNativeStruct(param))
			return "";
		if (param == types.String())
			return "\t\tstd::string " + name + "v = ToStd(*" + name + ");\n";
		return "";
	}

	std::string RefCopyBack(const Type* param, const std::string& name, TypeTable& types, bool isRef)
	{
		if (!isRef)
			return "";
		if (param == types.String())
			return "\t\t*" + name + " = MakeString(" + name + "v);\n";
		if (IsNativeStruct(param)) {
			std::ostringstream body;
			for (const FieldInfo& field : param->fields) {
				if (field.type == types.String())
					body << "\t\t" << name << "->" << field.name << " = MakeString(" << name << "v." << field.name << ");\n";
				else if (IsNativeEnum(field.type))
					body << "\t\t" << name << "->" << field.name << " = static_cast<long long>(" << name << "v." << field.name << ");\n";
				else
					body << "\t\t" << name << "->" << field.name << " = " << name << "v." << field.name << ";\n";
			}
			return body.str();
		}
		return "";
	}

	void EmitStructSetup(const Type* param, const std::string& name, std::ostringstream& body, TypeTable& types)
	{
		body << "\t\t" << param->name << " " << name << "v;\n";
		for (const FieldInfo& field : param->fields) {
			if (field.type == types.String())
				body << "\t\t" << name << "v." << field.name << " = ToStd(" << name << "->" << field.name << ");\n";
			else if (IsNativeEnum(field.type))
				body << "\t\t" << name << "v." << field.name
				<< " = static_cast<" << field.type->name << ">(" << name << "->" << field.name << ");\n";
			else
				body << "\t\t" << name << "v." << field.name << " = " << name << "->" << field.name << ";\n";
		}
	}

	std::string EmitStructReturn(const Type* result, const std::string& call, TypeTable& types, const std::string& copyBack)
	{
		std::ostringstream body;
		body << "\t\t" << result->name << " r = " << call << ";\n";
		body << copyBack;
		body << "\t\tBl" << result->name << "* out = new Bl" << result->name << ";\n";
		for (const FieldInfo& field : result->fields) {
			if (field.type == types.String())
				body << "\t\tout->" << field.name << " = MakeString(r." << field.name << ");\n";
			else if (IsNativeEnum(field.type))
				body << "\t\tout->" << field.name
				<< " = static_cast<long long>(r." << field.name << ");\n";
			else
				body << "\t\tout->" << field.name << " = r." << field.name << ";\n";
		}
		body << "\t\treturn out;\n";
		return body.str();
	}
}

bool GenerateShim(
	const llvm::Module& module,
	const NativeRegistry& natives,
	TypeTable& types,
	std::string& source,
	std::string& error)
{
	return GenerateShimMulti({ &module }, {}, natives, types, source, error);
}

bool GenerateShimMulti(
	const std::vector<const llvm::Module*>& modules,
	const std::set<std::string>& extraNatives,
	const NativeRegistry& natives,
	TypeTable& types,
	std::string& source,
	std::string& error)
{
	std::map<std::string, const NativeFunction*> byMangled;
	for (const NativeFunction& function : natives.Functions()) {
		if (function.isMethod)
			continue;
		const std::string mangled = MangleName(function.name, function.params);
		byMangled[function.library.empty() ? mangled : function.library + "__" + mangled] = &function;
	}

	std::set<std::string> headers;
	std::set<std::string> emitted;
	std::vector<const Type*> mirrorOrder;
	std::set<const Type*> mirrorSeen;
	std::ostringstream decls;
	std::ostringstream bodies;

	std::vector<std::pair<std::string, const NativeFunction*>> queue;
	for (const llvm::Module* module : modules) {
		if (!module)
			continue;
		for (const llvm::Function& function : *module) {
			if (!function.isDeclaration())
				continue;
			auto found = byMangled.find(function.getName().str());
			if (found == byMangled.end())
				continue;
			if (!emitted.insert(function.getName().str()).second)
				continue;
			queue.emplace_back(function.getName().str(), found->second);
		}
	}
	for (const std::string& mangled : extraNatives) {
		auto found = byMangled.find(mangled);
		if (found == byMangled.end())
			continue;
		if (!emitted.insert(mangled).second)
			continue;
		queue.emplace_back(mangled, found->second);
	}

	for (const auto& entry : queue) {
		const std::string& mangledName = entry.first;
		const NativeFunction& native = *entry.second;
		const std::string result = CType(native.returnType, types, false);
		bool supported = !result.empty();

		std::vector<std::pair<std::string, std::string>> params;
		std::ostringstream arguments;
		std::ostringstream setup;
		std::ostringstream copyBack;
		for (std::size_t i = 0; i < native.params.size(); i++) {
			const bool isRef = IsRefParam(native, i);
			const std::string type = isRef
				? RefType(native.params[i], types)
				: CType(native.params[i], types, true);
			supported = supported && !type.empty();
			const std::string name = "a" + std::to_string(i);
			params.emplace_back(type, name);
			if (IsNativeStruct(native.params[i])) {
				CollectMirrors(native.params[i], mirrorOrder, mirrorSeen);
				EmitStructSetup(native.params[i], name, setup, types);
			}
			setup << RefSetup(native.params[i], name, types, isRef);
			copyBack << RefCopyBack(native.params[i], name, types, isRef);
			arguments << (i ? ", " : "") << BuildArgument(native.params[i], name, types, isRef);
		}

		std::string templateText;
		for (std::size_t i = 0; i < native.cppTemplateArgs.size(); i++) {
			const std::string spelled = CppName(native.cppTemplateArgs[i], types);
			supported = supported && !spelled.empty();
			templateText += (i ? ", " : "") + spelled;
		}
		if (!templateText.empty())
			templateText = "<" + templateText + ">";

		if (IsNativeStruct(native.returnType))
			CollectMirrors(native.returnType, mirrorOrder, mirrorSeen);

		if (!supported) {
			error = "'" + native.library + "." + native.name + "' uses a type that cannot cross the native boundary yet";
			return false;
		}

		CollectHeaders(native.cppHeader, headers);

		const std::string call = native.cppCall + templateText + "(" + arguments.str() + ")";

		EmitSignature(decls, result, mangledName, params);
		decls << ";\n";

		// clang reports errors in this wrapper against this name instead of the temporary shim file
		bodies << "#line 1 \""
			<< (native.library.empty() ? std::string() : "library '" + native.library + "', ")
			<< "native fn " << native.name << "\"\n";
		EmitSignature(bodies, result, mangledName, params);
		bodies << "\n{\n"
			<< "\ttry {\n" << setup.str();
		if (native.returnType == types.Void()) {
			bodies << "\t\t" << call << ";\n";
			bodies << copyBack.str();
		}
		else if (native.returnType == types.String()) {
			bodies << "\t\tBlString* result = MakeString(" << call << ");\n";
			bodies << copyBack.str();
			bodies << "\t\treturn result;\n";
		}
		else if (IsNativeEnum(native.returnType)) {
			bodies << "\t\tlong long result = static_cast<long long>(" << call << ");\n";
			bodies << copyBack.str();
			bodies << "\t\treturn result;\n";
		}
		else if (IsNativeStruct(native.returnType))
			bodies << EmitStructReturn(native.returnType, call, types, copyBack.str());
		else {
			bodies << "\t\t" << result << " result = " << call << ";\n";
			bodies << copyBack.str();
			bodies << "\t\treturn result;\n";
		}
		bodies << "\t}\n\tcatch (const NativeError& error) {\n"
			<< "\t\tbl_native_panic(error.message.c_str());\n\t}\n"
			<< "\tcatch (const std::exception& error) {\n"
			<< "\t\tbl_native_panic(error.what());\n\t}\n"
			<< "\tcatch (...) {\n"
			<< "\t\tbl_native_panic(\"unknown C++ exception in a native function\");\n\t}\n}\n\n";
	}

	std::ostringstream mirrors;
	for (const Type* type : mirrorOrder)
		mirrors << EmitMirror(type, types);

	std::ostringstream text;
	text << "// Generated by Bytevite. Do not edit.\n";
	text << "#include <exception>\n";
	text << "#include <string>\n";
	text << "#include \"backend/runtime/Runtime.h\"\n";
	text << "#include \"runtime/NativeRegistry.h\"\n";
	for (const std::string& header : headers)
		text << "#include " << header << "\n";
	text << "\n";
	if (!mirrorOrder.empty())
		text << mirrors.str() << "\n";
	text << "extern \"C\" {\n";
	text << decls.str();
	text << "}\n\n";
	text << bodies.str();
	source = text.str();
	return true;
}