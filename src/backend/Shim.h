#ifndef SHIM_H
#define SHIM_H
#include <set>
#include <string>
#include <vector>
#include <llvm/IR/Module.h>
#include "../runtime/NativeRegistry.h"
#include "../semantic/TypeTable.h"

bool GenerateShim(
	const llvm::Module& module,
	const NativeRegistry& natives,
	TypeTable& types,
	std::string& source,
	std::string& error
);

bool GenerateShimMulti(
	const std::vector<const llvm::Module*>& modules,
	const std::set<std::string>& extraNatives,
	const NativeRegistry& natives,
	TypeTable& types,
	std::string& source,
	std::string& error
);

#endif // !SHIM_H
