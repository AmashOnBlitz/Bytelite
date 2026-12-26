#include "TypeTable.h"

Type* TypeTable::Make(TypeKind kind, const std::string& name)
{
	mAll.push_back(std::make_unique<Type>(kind, name));
	Type* created = mAll.back().get();
	mByName[name] = created;
	return created;
}

TypeTable::TypeTable()
{
	mError = Make(TypeKind::Error, "<error>");
	mVoid = Make(TypeKind::Void, "Void");
	mInt = Make(TypeKind::Int, "Int");
	mFloat = Make(TypeKind::Float, "Float");
	mBool = Make(TypeKind::Bool, "Bool");
	mString = Make(TypeKind::String, "String");
	mNull = Make(TypeKind::Null, "Null");
		mErrorType = Make(TypeKind::Class, "Error");
		AddField(mErrorType, "message", mString, true);
}

const Type* TypeTable::ArrayOf(const Type* element)
{
	std::string name = element->name + "[]";
	auto found = mByName.find(name);
	if (found != mByName.end()) return found->second;

	Type* created = Make(TypeKind::Array, name);
	created->element = element;
	return created;
}

const Type* TypeTable::FunctionOf(
	const std::vector<const Type*>& params,
	const Type* returnType
)
{
	std::string name = "Function(";

	for (size_t i = 0; i < params.size(); ++i) {
		if (i > 0) name += ", ";
		name += params[i]->name;
	}

	name += ") -> " + returnType->name;
	auto found = mByName.find(name);
	if (found != mByName.end()) 
		return found->second;

	Type* created = Make(TypeKind::Function, name);
	created->params = params;
	created->returnType = returnType;

	return created;
}

const Type* TypeTable::NullableOf(const Type* element)
{
	if (!element) return nullptr;
	if (element->kind == TypeKind::Null) return element;
	if (element->kind == TypeKind::Nullable) return element;

	std::string name = element->name + "?";
	auto found = mByName.find(name);
	if (found != mByName.end()) return found->second;

	Type* created = Make(TypeKind::Nullable, name);
	created->element = element;
	return created;
}

const Type* TypeTable::DeclareUser(const std::string& name, bool isClass)
{
	if (mByName.contains(name))
		return nullptr;

	return Make(
		isClass ? TypeKind::Class : TypeKind::Struct,
		name
	);
}

const Type* TypeTable::DeclareEnum(const std::string& name, bool isNative)
{
        if (mByName.contains(name))
                return nullptr;

        Type* created = Make(TypeKind::Enum, name);
        created->isNative = isNative;
        return created;
}

std::vector<std::string> TypeTable::SplitTypeList(const std::string& text) const
{
	std::vector<std::string> items;
	std::string current;
	int depth = 0;

	for (char ch : text) {
		if (ch == '(' || ch == '[') depth++;
		else if (ch == ')' || ch == ']') depth--;

		if (ch == ',' && depth == 0) {
			items.push_back(current);
			current.clear();
			continue;
		}
		current += ch;
	}
	if (!current.empty() || !items.empty())
		items.push_back(current);
	return items;
}

const Type* TypeTable::FunctionFromSpelling(const std::string& name)
{
	const std::string marker = "Function(";
	if (name.compare(0, marker.size(), marker) != 0)
		return nullptr;

	const std::size_t close = name.find(") -> ", marker.size());
	if (close == std::string::npos)
		return nullptr;

	std::vector<const Type*> params;
	std::string inner = name.substr(marker.size(), close - marker.size());
	for (std::string& item : SplitTypeList(inner)) {
		const std::size_t first = item.find_first_not_of(' ');
		if (first == std::string::npos) continue;
		item = item.substr(first, item.find_last_not_of(' ') - first + 1);
		const Type* type = Find(item);
		if (!type) return nullptr;
		params.push_back(type);
	}

	const std::string returnName = name.substr(close + 5);
	const Type* returnType = Find(returnName);
	if (!returnType) return nullptr;
	return FunctionOf(params, returnType);
}

const Type* TypeTable::Find(const std::string& name)
{
	if (name.size() >= 2 &&
		name.compare(name.size() - 2, 2, "[]") == 0)
	{
		std::string elementName = name.substr(0, name.size() - 2);

		const Type* element = Find(elementName);
		if (!element) return nullptr;

		return ArrayOf(element);
	}

	if (name.size() >= 1 && name.back() == '?')
	{
		std::string elementName = name.substr(0, name.size() - 1);
		const Type* element = Find(elementName);
		if (!element) return nullptr;
		return NullableOf(element);
	}

	auto found = mByName.find(name);

	if (found != mByName.end())
		return found->second;

	const Type* function = FunctionFromSpelling(name);
	if (function)
		return function;

	return nullptr;
}

const Type* TypeTable::DeclareNative(const std::string& name, bool isClass)
{
	const Type* created = DeclareUser(name, isClass);
	if (!created)
		return nullptr;

	Type* type = mByName.at(name);
	type->isNative = true;
	return type;
}

const Type* TypeTable::DeclareNativeEnum(const std::string& name)
{
        const Type* created = DeclareEnum(name, true);
        return created;
}

void TypeTable::AddField(
	const Type* owner,
	const std::string& name,
	const Type* fieldType,
	bool isMutable,
	bool isPrivate
)
{
	Type* type = mByName.at(owner->name);
	type->fields.push_back({
		name,
		fieldType,
		isMutable,
		isPrivate
	});
}

void TypeTable::AddEnumValue(const Type* owner, const std::string& name, long long value)
{
        Type* type = mByName.at(owner->name);
        type->enumValues.push_back({ name, value });
}