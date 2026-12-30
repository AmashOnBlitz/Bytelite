#ifndef BACKEND_H
#define BACKEND_H
#include <memory>
#include <string>
#include <vector>
#include <llvm/IR/Module.h>

namespace llvm {
	class TargetMachine;
}

class BuildCache;

enum class OptLevel {
	O0,
	O1,
	O2,
	O3
};

struct LinkOptions {
	int ltoLevel = 2;
	bool thinLto = false;
	std::string thinLtoCacheDir;
	unsigned thinLtoJobs = 0;
	const BuildCache* cache = nullptr;
};

class Backend {
public:
	Backend();
	~Backend();

	bool Initialize(llvm::Module& module, std::string& error);
	void Optimize(llvm::Module& module, OptLevel level, bool preLink = false, bool thinLto = false);
	bool EmitObject(
		llvm::Module& module,
		const std::string& path,
		std::string& error
	);
	static std::string BitcodeBytes(llvm::Module& module, bool thinLto);

	bool Link(
		const std::vector<std::string>& objects,
		const std::string& shim,
		const std::string& output,
		bool debug,
		const LinkOptions& options,
		std::string& error
	);

	bool Run(const std::string& program, std::string& error);

private:
	std::unique_ptr<llvm::TargetMachine> mMachine;
	std::string mMachineTriple;
};

#endif // !BACKEND_H
