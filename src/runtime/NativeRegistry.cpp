#include "NativeRegistry.h"
#include <cctype>

namespace {

	std::string Hex(char ch)
	{
		const char* digits = "0123456789abcdef";
		const unsigned char value = static_cast<unsigned char>(ch);
		std::string text = "_x";
		text += digits[value >> 4];
		text += digits[value & 15];
		return text;
	}

	std::string SpellType(const Type* type)
	{
		std::string text;
		const std::string name = type ? type->name : "Unknown";
		for (std::size_t i = 0; i < name.size(); i++) {
			if (name[i] == '[' && i + 1 < name.size() && name[i + 1] == ']') {
				text += "Arr";
				i++;
			}
			else if (name[i] == '?')
				text += "Opt";
			else if (std::isalnum(static_cast<unsigned char>(name[i])) || name[i] == '_')
				text += name[i];
			else
				text += Hex(name[i]);
		}
		return text;
	}

	std::string SpellName(const std::string& name)
	{
		std::string text;
		for (char ch : name) {
			if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_')
				text += ch;
			else if (ch == '<' || ch == ',')
				text += '_';
			else if (ch == '>')
				continue;
			else
				text += Hex(ch);
		}
		return text;
	}
}

bool NativeRegistry::Add(const NativeFunction& function)
{
	if (FindExact(function.library, function.name, function.params) != nullptr)
		return false;

	mFunctions.push_back(function);
	return true;
}

bool NativeRegistry::AddConstant(const NativeConstant& constant)
{
	if (FindConstant(constant.library, constant.name) != nullptr)
		return false;

	mConstants.push_back(constant);
	return true;
}

std::vector<const NativeFunction*> NativeRegistry::FindByName(const std::string& name) const
{
	std::vector<const NativeFunction*> found;
	for (const NativeFunction& function : mFunctions) {
		if (function.name == name)
			found.push_back(&function);
	}
	return found;
}

const NativeFunction* NativeRegistry::FindExact(
	const std::string& name,
	const std::vector<const Type*>& params) const
{
	for (const NativeFunction& function : mFunctions) {
		if (function.name == name && function.params == params)
			return &function;
	}
	return nullptr;
}

const NativeConstant* NativeRegistry::FindConstant(const std::string& name) const
{
	for (const NativeConstant& constant : mConstants) {
		if (constant.name == name)
			return &constant;
	}
	return nullptr;
}

std::vector<const NativeFunction*> NativeRegistry::FindByLibrary(
	const std::string& library,
	const std::string& name) const
{
	std::vector<const NativeFunction*> found;
	for (const NativeFunction& function : mFunctions) {
		if (function.library == library && function.name == name)
			found.push_back(&function);
	}
	return found;
}

const NativeFunction* NativeRegistry::FindExact(
	const std::string& library,
	const std::string& name,
	const std::vector<const Type*>& params) const
{
	for (const NativeFunction& function : mFunctions) {
		if (function.library == library && function.name == name && function.params == params)
			return &function;
	}
	return nullptr;
}

const NativeConstant* NativeRegistry::FindConstant(
	const std::string& library,
	const std::string& name) const
{
	for (const NativeConstant& constant : mConstants) {
		if (constant.library == library && constant.name == name)
			return &constant;
	}
	return nullptr;
}

std::string MangleName(
	const std::string& name,
	const std::vector<const Type*>& params)
{
	std::string text = SpellName(name) + "__";
	for (std::size_t i = 0; i < params.size(); i++) {
		if (i > 0) text += "_";
		text += SpellType(params[i]);
	}
	return text;
}