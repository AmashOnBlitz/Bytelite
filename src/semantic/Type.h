#ifndef TYPE_H
#define TYPE_H
#include <string>
#include <vector>
#include <utility>

enum class TypeKind {
	Error,
	Void,
	Int,
	Float,
	Bool,
	String,
	Array,
	Struct,
	Class,
        Enum,
	Function,
	Null,
	Nullable
};

class Type;

struct FieldInfo {
	std::string name;
	const Type* type;
	bool isMutable;
	bool isPrivate = false;
};

struct EnumInfo {
        std::string name;
        long long value;
};

class Type {
public:
	TypeKind kind;
	std::string name;
	const Type* element = nullptr;
	std::vector<const Type*> params;
	const Type* returnType = nullptr;
	std::vector<FieldInfo> fields;
        std::vector<EnumInfo> enumValues;
	bool isNative = false;

	Type(TypeKind k, std::string n) : kind(k), name(std::move(n)) {
	
	}

	bool IsNumeric() const { 
		return kind == TypeKind::Int || kind == TypeKind::Float; 
	}
	bool IsUserType() const 
	{
		return kind == TypeKind::Struct || kind == TypeKind::Class; 
	}
	bool IsNullable() const
	{
		return kind == TypeKind::Nullable;
	}
	const Type* GetUnderlying() const
	{
		return element;
	}
};

#endif // !TYPE_H