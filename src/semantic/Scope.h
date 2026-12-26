#pragma once

#include <map>
#include <string>
#include <vector>
#include "Type.h"

enum class SymbolKind {
	Variable,
	Parameter,
	Global
};

struct Symbol {
	SymbolKind kind;
	std::string name;
	const Type* type;
	bool isMutable;
	int line;
	int column;
	int id = 0;
	bool isRef = false;
};

class Scope {
public:
	explicit Scope(Scope* parent = nullptr) : mParent(parent) {}

	bool Declare(const Symbol& symbol);

	const Symbol* Lookup(const std::string& name) const;
	Symbol* Lookup(const std::string& name);
	const Symbol* LookupLocal(const std::string& name) const;
	Scope* Parent() const { return mParent; }
	std::vector<std::string> Names() const;

private:
	Scope* mParent;
	std::map<std::string, Symbol> mSymbols;
};