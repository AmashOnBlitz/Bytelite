#ifndef NATIVEREGISTRY_H
#define NATIVEREGISTRY_H

#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "Value.h"
#include "../semantic/Type.h"

struct NativeError {
    std::string message;
};

using NativeImpl = std::function<Value(const std::vector<Value>&)>;

struct NativeFunction {
    std::string name;
    std::string library;

    std::vector<const Type*> params;
    std::vector<bool> refs;
    const Type* returnType = nullptr;

    NativeImpl impl;

    std::string cppCall;
    std::string cppHeader;

    bool isMethod = false;
	std::vector<const Type*> cppTemplateArgs;
};

struct NativeConstant {
    std::string name;
    std::string library;

    const Type* type = nullptr;
    Value value;

    std::string cppExpr;
    std::string cppHeader;
};

class NativeRegistry {
public:
    bool Add(const NativeFunction& function);
    bool AddConstant(const NativeConstant& constant);

    std::vector<const NativeFunction*> FindByName(
        const std::string& name
    ) const;

    const NativeFunction* FindExact(
        const std::string& name,
        const std::vector<const Type*>& params
    ) const;

    const NativeConstant* FindConstant(
        const std::string& name
    ) const;

    std::vector<const NativeFunction*> FindByLibrary(
        const std::string& library,
        const std::string& name
    ) const;

    const NativeFunction* FindExact(
        const std::string& library,
        const std::string& name,
        const std::vector<const Type*>& params
    ) const;

    const NativeConstant* FindConstant(
        const std::string& library,
        const std::string& name
    ) const;

    const std::deque<NativeFunction>& Functions() const {
        return mFunctions;
    }

    const std::deque<NativeConstant>& Constants() const {
        return mConstants;
    }

private:
    std::deque<NativeFunction> mFunctions;
    std::deque<NativeConstant> mConstants;
};

std::string MangleName(
    const std::string& name,
    const std::vector<const Type*>& params
);

#endif // NATIVEREGISTRY_H
