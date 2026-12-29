#ifndef BACKEND_H
#define BACKEND_H
#include <memory>
#include <string>
#include <llvm/IR/Module.h>

namespace llvm {
	class TargetMachine;
}

enum class OptLevel {
	O0,
	O1,
	O2,
	O3
};

class Backend {
public:
	Backend();
	~Backend();

	bool Initialize(llvm::Module& module, std::string& error);
	void Optimize(llvm::Module& module, OptLevel level);
	bool EmitObject(
		llvm::Module& module,
		const std::string& path,
		std::string& error
	);
	bool Link(
		const std::string& object,
		const std::string& shim,
		const std::string& output,
		bool debug,
		std::string& error
	);
	bool Run(const std::string& program, std::string& error);

private:
	std::unique_ptr<llvm::TargetMachine> mMachine;
};

#endif // !BACKEND_H
