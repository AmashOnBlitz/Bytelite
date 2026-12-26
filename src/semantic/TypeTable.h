#ifndef TYPETABLE_H
#define TYPETABLE_H
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "Type.h"
#include <utility>

class TypeTable {
public:
	TypeTable();

	const Type* Error() const {
		return mError; 
	}
	const Type* Void() const { 
		return mVoid; 
	}
	const Type* Int() const {
		return mInt; 
	}
	const Type* Float() const { 
		return mFloat; 
	}
	const Type* Bool() const 
	{ 
		return mBool; 
	}
	const Type* String() const 
	{
		return mString; 
	}
	const Type* Null() const
	{
		return mNull;
	}
		const Type* ErrorType() const
		{
				return mErrorType;
		}

	const Type* ArrayOf(const Type* element);
	const Type* FunctionOf(
		const std::vector<const Type*>& params,
		const Type* returnType
	);
	const Type* NullableOf(const Type* element);

	const Type* DeclareUser(const std::string& name, bool isClass);
        const Type* DeclareEnum(const std::string& name, bool isNative);
	const Type* Find(const std::string& name);

	const Type* DeclareNative(const std::string& name, bool isClass);
        const Type* DeclareNativeEnum(const std::string& name);
	const Type* FunctionFromSpelling(const std::string& name);
	void AddField(
		const Type* owner,
		const std::string& name,
		const Type* fieldType,
		bool isMutable,
		bool isPrivate = false
	);
        void AddEnumValue(const Type* owner, const std::string& name, long long value);

private:
	Type* Make(TypeKind kind, const std::string& name);
	std::vector<std::string> SplitTypeList(const std::string& text) const;

	std::vector<std::unique_ptr<Type>> mAll;
	std::map<std::string, Type*> mByName;
	Type* mError;
	Type* mVoid;
	Type* mInt;
	Type* mFloat;
	Type* mBool;
	Type* mString;
	Type* mNull;
		Type* mErrorType;
};

#endif // !TYPETABLE_H