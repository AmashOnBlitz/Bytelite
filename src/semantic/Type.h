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
	Function,
	Null
};

class Type;

struct FieldInfo {
	std::string name;
	const Type* type;
	bool isMutable;
	bool isPrivate = false;
};

class Type {
public:
	TypeKind kind;
	std::string name;
	const Type* element = nullptr;
	std::vector<const Type*> params;
	const Type* returnType = nullptr;
	std::vector<FieldInfo> fields;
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
};

#endif // !TYPE_H