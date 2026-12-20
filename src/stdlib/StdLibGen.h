#ifndef STDLIBGEN_H
#define STDLIBGEN_H
#include <string>
#include <vector>
#include "../runtime/NativeRegistry.h"

// Writes one <library>.byt per stdlib library: the native fn declarations,
// straight from the registry, so the C++ side stays the only source.
std::vector<std::string> StdLibNames(const NativeRegistry& registry);

std::string GenerateLibrarySource(
	const NativeRegistry& registry,
	const std::string& library
);

bool WriteStdLibFiles(
	const NativeRegistry& registry,
	const std::string& directory,
	std::vector<std::string>& written,
	std::string& error
);

#endif // !STDLIBGEN_H
