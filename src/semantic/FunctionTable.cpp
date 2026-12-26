#include "FunctionTable.h"

namespace {

	int ConversionCost(const Type* arg, const Type* param)
	{
		if (arg == param) return 0;
		if (arg->kind == TypeKind::Int && param->kind == TypeKind::Float) return 1;

		if (param->kind == TypeKind::Nullable) {
			const Type* underlying = param->GetUnderlying();
			if (arg->kind == TypeKind::Null) return 1;
			if (arg == underlying) return 1;
			if (arg->kind == TypeKind::Int && underlying->kind == TypeKind::Float) return 2;
		}
		return -1;
	}
}

FunctionSymbol* FunctionTable::Add(const FunctionSymbol& symbol)
{
	if (FindExact(symbol.library, symbol.name, symbol.params) != nullptr)
		return nullptr;

	mAll.push_back(symbol);
	FunctionSymbol* added = &mAll.back();

	added->mangled = MangleName(added->name, added->params);
	if (!added->library.empty())
		added->mangled = added->library + "__" + added->mangled;

	mByName[added->name].push_back(added);
	return added;
}

std::vector<const FunctionSymbol*> FunctionTable::FindByName(const std::string& name) const
{
	std::vector<const FunctionSymbol*> found;
	auto it = mByName.find(name);
	if (it == mByName.end()) return found;

	for (const FunctionSymbol* symbol : it->second)
		found.push_back(symbol);
	return found;
}

const FunctionSymbol* FunctionTable::FindExact(
	const std::string& library,
	const std::string& name,
	const std::vector<const Type*>& params
) const
{
	auto it = mByName.find(name);
	if (it == mByName.end()) return nullptr;

	for (const FunctionSymbol* symbol : it->second) {
		if (symbol->library == library && symbol->params == params)
			return symbol;
	}
	return nullptr;
}

std::vector<std::string> FunctionTable::Names() const
{
	std::vector<std::string> names;
	for (const auto& entry : mByName) names.push_back(entry.first);
	return names;
}

ResolveResult ResolveCall(
	const std::vector<const FunctionSymbol*>& pool,
	const std::vector<const Type*>& args
)
{
	ResolveResult result;

	int bestCost = -1;
	std::vector<const FunctionSymbol*> tied;

	for (const FunctionSymbol* function : pool) {
		if (function->params.size() != args.size()) continue;

		int cost = 0;
		bool fits = true;
		for (std::size_t i = 0; i < args.size(); i++) {
			int c = ConversionCost(args[i], function->params[i]);
			if (c < 0) {
				fits = false;
				break;
			}
			cost += c;
		}
		if (!fits) continue;

		if (bestCost == -1 || cost < bestCost) {
			bestCost = cost;
			tied.clear();
			tied.push_back(function);
		}
		else if (cost == bestCost) {
			tied.push_back(function);
		}
	}

	if (tied.empty()) return result;

	if (tied.size() > 1) {
		std::vector<const FunctionSymbol*> plain;
		for (const FunctionSymbol* function : tied) {
			if (!function->isGenericInstance) plain.push_back(function);
		}
		if (!plain.empty()) tied = plain;
	}

	if (tied.size() > 1) {
		std::vector<const FunctionSymbol*> kept;
		for (const FunctionSymbol* function : tied) {
			bool hidden = false;
			if (!function->library.empty()) {
				for (const FunctionSymbol* other : tied) {
					if (other->library.empty() && other->params == function->params)
						hidden = true;
				}
			}
			if (!hidden) kept.push_back(function);
		}
		tied = kept;
	}

	if (tied.size() == 1) {
		result.status = ResolveStatus::Found;
		result.function = tied[0];
		return result;
	}

	result.status = ResolveStatus::Ambiguous;
	result.tied = tied;
	return result;
}

std::string SignatureOf(const FunctionSymbol& function)
{
	std::string text;
	if (!function.library.empty()) text += function.library + ".";
	text += function.name + "(";
	for (std::size_t i = 0; i < function.params.size(); i++) {
		if (i > 0) text += ", ";
		if (i < function.paramRefs.size() && function.paramRefs[i]) text += "ref ";
		text += function.params[i]->name;
	}
	return text + ")";
}