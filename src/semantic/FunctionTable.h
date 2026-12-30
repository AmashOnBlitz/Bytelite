#ifndef FUNCTIONTABLE_H
#define FUNCTIONTABLE_H
#include <deque>
#include <map>
#include <string>
#include <vector>
#include "Type.h"
#include "../runtime/NativeRegistry.h"

class FunctionStatement;

struct FunctionSymbol {
	std::string name;
	std::string library;
	std::vector<const Type*> params;
	std::vector<bool> paramRefs;
	const Type* returnType = nullptr;

	const NativeFunction* native = nullptr;
	FunctionStatement* decl = nullptr;
	const Type* owner = nullptr;
	bool isMethod = false;
	bool isPrivate = false;
	bool isGenericInstance = false;

	int line = 0;
	int column = 0;
	std::string mangled;
};

enum class ResolveStatus {
	Found,
	NoMatch,
	Ambiguous
};

struct ResolveResult {
	ResolveStatus status = ResolveStatus::NoMatch;
	const FunctionSymbol* function = nullptr;
	std::vector<const FunctionSymbol*> tied;
};

class FunctionTable {
public:
	FunctionSymbol* Add(const FunctionSymbol& symbol);

	const std::deque<FunctionSymbol>& All() const { return mAll; }

	std::vector<const FunctionSymbol*> FindByName(const std::string& name) const;

	const FunctionSymbol* FindExact(
		const std::string& library,
		const std::string& name,
		const std::vector<const Type*>& params
	) const;

	std::vector<std::string> Names() const;

private:
	std::deque<FunctionSymbol> mAll;
	std::map<std::string, std::vector<FunctionSymbol*>> mByName;
};

ResolveResult ResolveCall(
	const std::vector<const FunctionSymbol*>& pool,
	const std::vector<const Type*>& args
);

std::string SignatureOf(const FunctionSymbol& function);

#endif