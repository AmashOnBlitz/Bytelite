#include "Scope.h"

bool Scope::Declare(const Symbol& symbol)
{
	auto [it, inserted] = mSymbols.emplace(symbol.name, symbol);
	return inserted;
}

const Symbol* Scope::LookupLocal(const std::string& name) const {
    auto it = mSymbols.find(name);
    if (it == mSymbols.end())
        return nullptr;
    return &it->second;
}

std::vector<std::string> Scope::Names() const
{
    std::vector<std::string> names;
    for (const auto& entry : mSymbols) names.push_back(entry.first);
    return names;
}

const Symbol* Scope::Lookup(const std::string& name) const
{
    const Symbol* symbol = LookupLocal(name);
    if (symbol)
        return symbol;
    return mParent ? mParent->Lookup(name) : nullptr;
}

Symbol* Scope::Lookup(const std::string& name)
{
    auto it = mSymbols.find(name);
    if (it != mSymbols.end())
        return &it->second;
    return mParent ? mParent->Lookup(name) : nullptr;
}