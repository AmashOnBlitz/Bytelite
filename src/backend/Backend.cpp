#include "Backend.h"
#include <deque>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <vector>
#include "BuildInfo.h"
#include "BuildCache.h"
#include <llvm/Transforms/Utils/ModuleUtils.h>
#include <llvm/Analysis/ModuleSummaryAnalysis.h>
#include <llvm/Analysis/ProfileSummaryInfo.h>
#include <llvm/Bitcode/BitcodeWriter.h>
#include <llvm/Config/llvm-config.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/Transforms/Utils/NameAnonGlobals.h>
#if LLVM_VERSION_MAJOR >= 23
#include <llvm/Transforms/Utils/AssignGUID.h>
#endif
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>
#include <clang/Basic/Diagnostic.h>
#include <clang/Basic/DiagnosticOptions.h>
#include <clang/Basic/TargetInfo.h>
#include <clang/CodeGen/CodeGenAction.h>
#include <clang/Driver/Compilation.h>
#include <clang/Driver/Driver.h>
#include <clang/Driver/Job.h>
#include <clang/Driver/Tool.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/CompilerInvocation.h>
#include <clang/Frontend/TextDiagnosticPrinter.h>
#include <clang/Lex/PreprocessorOptions.h>
#include <llvm/Option/ArgList.h>
#include <lld/Common/Driver.h>
#include <lld/Common/CommonLinkerContext.h>
#include <clang/Basic/Diagnostic.h>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <llvm/TargetParser/Triple.h>
#include <thread>
#include "../diagnostics/Profiling.h"
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <limits.h>
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#include <climits>
#endif

LLD_HAS_DRIVER(elf)
LLD_HAS_DRIVER(coff)
LLD_HAS_DRIVER(macho)
LLD_HAS_DRIVER(mingw)

Backend::Backend() = default;

Backend::~Backend() = default;

bool Backend::Initialize(llvm::Module& module, std::string& error)
{
	static const bool targetsRegistered = [] {
		llvm::InitializeNativeTarget();
		llvm::InitializeNativeTargetAsmPrinter();
		llvm::InitializeNativeTargetAsmParser();
		return true;
	}();
	(void)targetsRegistered;

	if (!mMachine) {
		const std::string name = llvm::sys::getDefaultTargetTriple();
		llvm::TargetOptions options;

#if LLVM_VERSION_MAJOR >= 21
		const llvm::Triple triple(name);
		const llvm::Target* target = llvm::TargetRegistry::lookupTarget(triple, error);
		if (!target)
			return false;
		mMachine.reset(target->createTargetMachine(triple, "generic", "", options, llvm::Reloc::PIC_));
		if (!mMachine) {
			error = "cannot create a target machine for " + name;
			return false;
		}
		mMachineTriple = triple.str();
#elif LLVM_VERSION_MAJOR >= 19
		const llvm::Triple triple(name);
		const llvm::Target* target = llvm::TargetRegistry::lookupTarget(name, error);
		if (!target)
			return false;
		mMachine.reset(target->createTargetMachine(triple.str(), "generic", "", options, llvm::Reloc::PIC_));
		if (!mMachine) {
			error = "cannot create a target machine for " + name;
			return false;
		}
		mMachineTriple = triple.str();
#else
		const llvm::Target* target = llvm::TargetRegistry::lookupTarget(name, error);
		if (!target)
			return false;
		mMachine.reset(target->createTargetMachine(name, "generic", "", options, llvm::Reloc::PIC_));
		if (!mMachine) {
			error = "cannot create a target machine for " + name;
			return false;
		}
		mMachineTriple = name;
#endif
	}

	module.setTargetTriple(llvm::Triple(mMachineTriple));
	module.setDataLayout(mMachine->createDataLayout());
	return true;
}

void Backend::Optimize(llvm::Module& module, OptLevel level, bool preLink, bool thinLto) {
	llvm::LoopAnalysisManager loops;
	llvm::FunctionAnalysisManager functions;
	llvm::CGSCCAnalysisManager cgscc;
	llvm::ModuleAnalysisManager modules;


	llvm::PassBuilder builder(mMachine.get());
	builder.registerModuleAnalyses(modules);
	builder.registerCGSCCAnalyses(cgscc);
	builder.registerFunctionAnalyses(functions);
	builder.registerLoopAnalyses(loops);
	builder.crossRegisterProxies(loops, functions, cgscc, modules);

	llvm::OptimizationLevel wanted = llvm::OptimizationLevel::O0;
	if (level == OptLevel::O1) {
		wanted = llvm::OptimizationLevel::O1;
	}
	else if (level == OptLevel::O2) {
		wanted = llvm::OptimizationLevel::O2;
	}
	else if (level == OptLevel::O3) {
		wanted = llvm::OptimizationLevel::O3;
	}

	llvm::ModulePassManager pipeline;
	if (level == OptLevel::O0) {
		pipeline = builder.buildO0DefaultPipeline(wanted);
	}
	else if (!preLink) {
		pipeline = builder.buildPerModuleDefaultPipeline(wanted);
	}
	else if (thinLto) {
		pipeline = builder.buildThinLTOPreLinkDefaultPipeline(wanted);
	}
	else {
		pipeline = builder.buildLTOPreLinkDefaultPipeline(wanted);
	}
	pipeline.run(module, modules);
}

bool Backend::EmitObject(
	llvm::Module& module,
	const std::string& path,
	std::string& error)
{
	std::error_code code;
	llvm::raw_fd_ostream out(path, code, llvm::sys::fs::OF_None);
	if (code) {
		error = "cannot write '" + path + "': " + code.message();
		return false;
	}

	llvm::legacy::PassManager passes;
#if LLVM_VERSION_MAJOR >= 18
	const auto kind = llvm::CodeGenFileType::ObjectFile;
#else
	const auto kind = llvm::CGFT_ObjectFile;
#endif
	if (mMachine->addPassesToEmitFile(passes, out, nullptr, kind)) {
		error = "the target cannot emit object files";
		return false;
	}
	passes.run(module);
	out.flush();
	return true;
}

std::string Backend::BitcodeBytes(llvm::Module& module, bool thinLto)
{
	std::string bytes;
	llvm::raw_string_ostream out(bytes);
	if (thinLto) {
		llvm::nameUnamedGlobals(module);
#if LLVM_VERSION_MAJOR >= 23
		llvm::AssignGUIDPass::runOnModule(module);
#endif
		llvm::ProfileSummaryInfo summary(module);
		const llvm::ModuleSummaryIndex index = llvm::buildModuleSummaryIndex(module, nullptr, &summary);
		llvm::WriteBitcodeToFile(module, out, false, &index, true);
	}
	else {
		llvm::WriteBitcodeToFile(module, out);
	}
	out.flush();
	return bytes;
}

namespace {

	std::filesystem::path GetExeDir()
	{
#ifdef _WIN32
		wchar_t buffer[MAX_PATH];
		DWORD len = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
		if (len == 0 || len >= MAX_PATH)
			return std::filesystem::current_path();
		return std::filesystem::path(buffer).parent_path();
#elif defined(__APPLE__)
		char buffer[PATH_MAX];
		uint32_t size = sizeof(buffer);
		if (_NSGetExecutablePath(buffer, &size) == 0)
			return std::filesystem::weakly_canonical(buffer).parent_path();
		return std::filesystem::current_path();
#else
		char buffer[PATH_MAX];
		ssize_t len = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
		if (len <= 0) {
			auto found = llvm::sys::findProgramByName(bytevite::build::CLINAME);
			if (found && !found->empty())
				return std::filesystem::path(*found).parent_path();
			return std::filesystem::current_path();
		}
		buffer[len] = '\0';
		return std::filesystem::path(buffer).parent_path();
#endif
	}

	std::filesystem::path GetInstallRoot()
	{
		return GetExeDir().parent_path();
	}

	std::filesystem::path FindRuntimeLibrary()
	{
		namespace fs = std::filesystem;
		const std::string filename(bytevite::build::RUNTIME_LIB_FILENAME);
		const std::string libSubdir(bytevite::build::INSTALLED_LIB_SUBDIR);
		if (filename.empty() || libSubdir.empty())
			return {};
		fs::path candidate = GetInstallRoot() / libSubdir / filename;
		if (fs::exists(candidate))
			return fs::weakly_canonical(candidate);
		return {};
	}

	std::filesystem::path FindIncludeRoot()
	{
		namespace fs = std::filesystem;
		const std::string incSubdir(bytevite::build::INSTALLED_INCLUDE_SUBDIR);
		if (incSubdir.empty())
			return {};
		fs::path root = GetInstallRoot() / incSubdir;
		if (fs::exists(root / "backend" / "runtime" / "Runtime.h"))
			return fs::weakly_canonical(root);
		return {};
	}

	std::filesystem::path FindClangResourceDir()
	{
		namespace fs = std::filesystem;
		fs::path installed = GetInstallRoot() / "share" / "bytevite" / "clang-resource";
		if (fs::exists(installed / "include" / "stdarg.h"))
			return fs::weakly_canonical(installed);
		return {};
	}

	struct SysrootDirs {
		std::vector<std::string> include;
		std::vector<std::string> lib;
		std::string root;
		bool present = false;
		bool hasCxxHeaders = false;
	};

	SysrootDirs GetBundledSysroot()
	{
		SysrootDirs dirs;
#ifdef _WIN32
		namespace fs = std::filesystem;
		const fs::path sr = GetInstallRoot() / "share" / "bytevite" / "sysroot";
		dirs.root = sr.string();
		std::error_code ec;
		dirs.present = fs::exists(sr / "crt" / "include", ec);
		if (!dirs.present)
			return dirs;
		dirs.hasCxxHeaders = fs::exists(sr / "crt" / "include" / "string", ec);
		dirs.include = {
			(sr / "crt" / "include").string(),
			(sr / "sdk" / "include" / "ucrt").string(),
			(sr / "sdk" / "include" / "um").string(),
			(sr / "sdk" / "include" / "shared").string(),
		};
		dirs.lib = {
			(sr / "crt" / "lib" / "x86_64").string(),
			(sr / "sdk" / "lib" / "ucrt" / "x86_64").string(),
			(sr / "sdk" / "lib" / "um" / "x86_64").string(),
		};
#endif
		return dirs;
	}

#ifdef _WIN32
	void ApplyBundledSysroot()
	{
		const SysrootDirs sr = GetBundledSysroot();
		if (!sr.present) return;

		auto join = [](const std::vector<std::string>& v) {
			std::string s;
			for (const std::string& p : v) { if (!s.empty()) s += ";"; s += p; }
			return s;
		};
		auto prepend = [](const char* var, const std::string& add) {
			const char* old = std::getenv(var);
			std::string v = add + (old && *old ? ";" + std::string(old) : "");
			_putenv_s(var, v.c_str());
		};
		prepend("INCLUDE", join(sr.include));
		prepend("LIB", join(sr.lib));
	}
#endif

#ifdef __APPLE__
	bool RunTool(const std::string& command, std::string& output)
	{
		FILE* pipe = popen((command + " 2>&1").c_str(), "r");
		if (!pipe)
			return false;

		output.clear();
		char buffer[512];
		while (fgets(buffer, sizeof(buffer), pipe))
			output += buffer;
		const int status = pclose(pipe);

		while (!output.empty() && output.back() == '\n')
			output.pop_back();
		return status == 0;
	}

	bool HasCxxHeaders(const std::filesystem::path& sdk)
	{
		std::error_code code;
		return std::filesystem::exists(sdk / "usr" / "include" / "c++" / "v1" / "string", code);
	}

	std::string MacSdkHelp(const std::string& reason, const std::string& details)
	{
		std::string message = reason + "\n";
		if (!details.empty())
			message += "\n" + details + "\n";

		message +=
			"\nBytevite needs Apple's developer tools to build programs. Fix it with:\n"
			"\n"
			"  Without Xcode:   xcode-select --install\n"
			"\n"
			"  With Xcode:      sudo xcode-select -s /Applications/Xcode.app/Contents/Developer\n"
			"                   sudo xcodebuild -license accept\n"
			"                   sudo xcodebuild -runFirstLaunch\n"
			"\n"
			"Then run the build again.";
		return message;
	}

	bool ApplyMacSdk(std::string& error)
	{
		const char* current = std::getenv("SDKROOT");
		if (current && *current && HasCxxHeaders(current))
			return true;

		std::string output;
		if (!RunTool("/usr/bin/xcode-select -p", output)) {
			error = MacSdkHelp("Xcode command line tools are not set up", output);
			return false;
		}

		if (!RunTool("/usr/bin/xcrun --sdk macosx --show-sdk-path", output)) {
			const bool license = output.find("license") != std::string::npos;
			error = MacSdkHelp(license
							   ? "the Xcode license has not been accepted"
							   : "the macOS SDK could not be located", output);
			return false;
		}

		const std::string sdk = output.substr(output.find_last_of('\n') + 1);
		if (!HasCxxHeaders(sdk)) {
			error = MacSdkHelp("the macOS SDK at '" + sdk + "' has no C++ headers (broken or outdated install)", "");
			return false;
		}

		setenv("SDKROOT", sdk.c_str(), 1);
		return true;
	}
#endif

	bool CompileShimInProcess(
		const std::string& source,
		const std::filesystem::path& includeRoot,
		const std::filesystem::path& resourceDir,
		const std::string& triple,
		bool debug,
		int level,
		const std::filesystem::path& outputPath,
		std::string& error)
	{
		llvm::InitializeNativeTarget();
		llvm::InitializeNativeTargetAsmPrinter();
		llvm::InitializeNativeTargetAsmParser();

		namespace fs = std::filesystem;
		const fs::path sourcePath = outputPath.string() + ".shim.cpp";
		{
			std::ofstream file(sourcePath, std::ios::binary);
			if (!file) {
				error = "cannot write '" + sourcePath.string() + "'";
				return false;
			}
			file << source;
		}

#if LLVM_VERSION_MAJOR >= 21
		auto diagOpts = std::make_unique<clang::DiagnosticOptions>();
#else
		llvm::IntrusiveRefCntPtr<clang::DiagnosticOptions> diagOpts =
			new clang::DiagnosticOptions();
#endif
		llvm::IntrusiveRefCntPtr<llvm::vfs::FileSystem> realFs =
			llvm::vfs::getRealFileSystem();

		std::string diagOutput;
		llvm::raw_string_ostream diagStream(diagOutput);
#if LLVM_VERSION_MAJOR >= 21
		auto diagPrinter = std::make_unique<clang::TextDiagnosticPrinter>(
			diagStream, *diagOpts);
		llvm::IntrusiveRefCntPtr<clang::DiagnosticsEngine> diags =
			clang::CompilerInstance::createDiagnostics(
				*realFs, *diagOpts, diagPrinter.release(), true);
#else
		auto diagPrinter = std::make_unique<clang::TextDiagnosticPrinter>(
			diagStream, diagOpts.get());
		llvm::IntrusiveRefCntPtr<clang::DiagnosticsEngine> diags =
			clang::CompilerInstance::createDiagnostics(
				diagOpts.get(), diagPrinter.release(), true);
#endif

		const std::string outputStr = outputPath.string();
		const std::string sourceStr = sourcePath.string();
		const std::string includeStr = includeRoot.string();
		const std::string resourceStr = resourceDir.string();
		const std::string levelStr = "-O" + std::to_string(std::max(0, level));
		// Bundled MSVC CRT / Windows SDK headers, passed explicitly so a machine
		// without Visual Studio (e.g. a fresh Windows install of the MSIX) does
		// not depend on INCLUDE or on the driver discovering an MSVC install.
		const SysrootDirs sysroot = GetBundledSysroot();
		std::vector<const char*> driverArgs = {
				"bytevite",
				"-x", "c++",
				"-std=c++20",
				levelStr.c_str(),
				"-w",
				"-c",
				sourceStr.c_str(),
				"-o", outputStr.c_str(),
		};
		if (debug)
			driverArgs.push_back("-g");
		if (!includeStr.empty()) {
			driverArgs.push_back("-I");
			driverArgs.push_back(includeStr.c_str());
		}
		if (!resourceStr.empty()) {
			driverArgs.push_back("-resource-dir");
			driverArgs.push_back(resourceStr.c_str());
		}
		const std::string resourceIncludeStr = (resourceDir / "include").string();
		if (sysroot.present && std::getenv("BYTEVITE_BUNDLED_ONLY")) {
			driverArgs.push_back("-nostdinc");
			driverArgs.push_back("-isystem");
			driverArgs.push_back(resourceIncludeStr.c_str());
		}
		for (const std::string& dir : sysroot.include) {
			driverArgs.push_back("-isystem");
			driverArgs.push_back(dir.c_str());
		}

		clang::driver::Driver driver(
			"bytevite", triple, *diags, "bytevite LLVM linker", realFs);
		driver.setCheckInputsExist(true);
		std::unique_ptr<clang::driver::Compilation> comp(
			driver.BuildCompilation(driverArgs));
		if (!comp) {
			fs::remove(sourcePath);
			error = "driver failed to build compilation: " + diagOutput;
			return false;
		}
		const clang::driver::JobList& jobs = comp->getJobs();
		if (jobs.empty()) {
			fs::remove(sourcePath);
			error = "driver produced no jobs: " + diagOutput;
			return false;
		}
		const auto* cmd = llvm::dyn_cast<clang::driver::Command>(&*jobs.begin());
		if (!cmd) {
			fs::remove(sourcePath);
			error = "driver produced a non-Command job: " + diagOutput;
			return false;
		}
		llvm::opt::ArgStringList cc1Args = cmd->getArguments();

		clang::CompilerInstance ci;
		ci.setDiagnostics(diags.get());
#if LLVM_VERSION_MAJOR >= 21
		clang::CompilerInvocation& invocation = ci.getInvocation();
		if (!clang::CompilerInvocation::CreateFromArgs(
			invocation, cc1Args, *diags, "bytevite"))
		{
			fs::remove(sourcePath);
			error = "invalid cc1 invocation: " + diagOutput;
			return false;
		}
		ci.createFileManager();
		ci.createSourceManager();
#else
		auto invocationPtr = std::make_shared<clang::CompilerInvocation>();
		if (!clang::CompilerInvocation::CreateFromArgs(
			*invocationPtr, cc1Args, *diags, "bytevite"))
		{
			fs::remove(sourcePath);
			error = "invalid cc1 invocation: " + diagOutput;
			return false;
		}
		ci.setInvocation(invocationPtr);
		ci.createFileManager(realFs);
		ci.createSourceManager(ci.getFileManager());
#endif
		if (!ci.InitializeSourceManager(
			clang::FrontendInputFile(sourcePath.string(), clang::InputKind()))) {
			fs::remove(sourcePath);
			error = "cannot open shim source: " + diagOutput;
			return false;
		}

		clang::EmitObjAction action;
		if (!ci.ExecuteAction(action)) {
			fs::remove(sourcePath);
			error = "in-process compile failed: " + diagOutput;
#ifdef _WIN32
			// only a missing header points at the toolchain; other errors are in the code being compiled
			if (diagOutput.find("file not found") == std::string::npos) {}
			else if (!sysroot.present)
				error += "\nhint: the bundled toolchain sysroot was not found at '" + sysroot.root +
				"' and no Visual Studio install was usable. Reinstall Bytevite.";
			else if (!sysroot.hasCxxHeaders)
				error += "\nhint: the bundled sysroot at '" + sysroot.root +
				"' is incomplete (crt\\include\\string is missing). Reinstall Bytevite.";
#endif
			return false;
		}

		fs::remove(sourcePath);
		if (!diagOutput.empty())
			llvm::errs() << diagOutput;
		return true;
	}

	std::string LldFlavorForTriple(const llvm::Triple& triple)
	{
		switch (triple.getObjectFormat()) {
		case llvm::Triple::COFF:
			return "coff";
		case llvm::Triple::MachO:
			return "macho";
		case llvm::Triple::ELF:
		default:
			return "elf";
		}
	}

	bool ReadFileBytes(const std::filesystem::path& path, std::string& bytes);

	bool LinkInProcess(
		const std::vector<std::string>& objects,
		const std::filesystem::path& output,
		const std::string& triple,
		bool debug,
		const LinkOptions& options,
		std::string& error)
	{
		const llvm::Triple t(triple);
		const std::string flavor = LldFlavorForTriple(t);

#if LLVM_VERSION_MAJOR >= 21
		auto diagOpts = std::make_unique<clang::DiagnosticOptions>();
#else
		llvm::IntrusiveRefCntPtr<clang::DiagnosticOptions> diagOpts =
			new clang::DiagnosticOptions();
#endif
		llvm::IntrusiveRefCntPtr<llvm::vfs::FileSystem> realFs =
			llvm::vfs::getRealFileSystem();
		std::string diagOutput;
		llvm::raw_string_ostream diagStream(diagOutput);
#if LLVM_VERSION_MAJOR >= 21
		auto diagPrinter = std::make_unique<clang::TextDiagnosticPrinter>(
			diagStream, *diagOpts);
		llvm::IntrusiveRefCntPtr<clang::DiagnosticsEngine> diags =
			clang::CompilerInstance::createDiagnostics(
				*realFs, *diagOpts, diagPrinter.release(), true);
#else
		auto diagPrinter = std::make_unique<clang::TextDiagnosticPrinter>(
			diagStream, diagOpts.get());
		llvm::IntrusiveRefCntPtr<clang::DiagnosticsEngine> diags =
			clang::CompilerInstance::createDiagnostics(
				diagOpts.get(), diagPrinter.release(), true);
#endif

		const std::string outputStr = output.string();
		std::deque<std::string> argStorage;
		argStorage.push_back("bytevite");
		for (const std::string& o : objects) {
			if (o.size() >= 3 && o.compare(o.size() - 3, 3, ".bc") == 0) {
				argStorage.push_back("-Xlinker");
				argStorage.push_back(o);
			}
			else {
				argStorage.push_back(o);
			}
		}
		argStorage.push_back("-o");
		argStorage.push_back(outputStr);
		if (debug)
			argStorage.push_back("-g");
		if (flavor == "elf")
			argStorage.push_back("-static");

		std::vector<const char*> driverArgs;
		for (const std::string& a : argStorage)
			driverArgs.push_back(a.c_str());

		clang::driver::Driver driver(
			"bytevite", triple, *diags, "bytevite LLVM linker", realFs);
		driver.setCheckInputsExist(false);
		std::unique_ptr<clang::driver::Compilation> comp(
			driver.BuildCompilation(driverArgs));
		if (!comp) {
			error = "driver failed to build link compilation: " + diagOutput;
			return false;
		}

		std::deque<std::string> linkArgStorage;
		std::vector<const char*> argv;
		if (flavor == "elf")
			linkArgStorage.push_back("ld.lld");
		else if (flavor == "coff")
			linkArgStorage.push_back("lld-link");
		else
			linkArgStorage.push_back("ld64.lld");

		const clang::driver::JobList& jobs = comp->getJobs();
		bool gotLink = false;
		for (const auto& job : jobs) {
			const auto* cmd = llvm::dyn_cast<clang::driver::Command>(&job);
			if (!cmd) continue;
			bool isCc1 = false;
			for (const auto* arg : cmd->getArguments())
				if (arg && std::string_view(arg) == "-cc1")
					isCc1 = true;
			if (isCc1)
				continue;
			for (const auto* arg : cmd->getArguments())
				linkArgStorage.push_back(arg);
			gotLink = true;
			break;
		}
		if (!gotLink) {
			error = "driver produced no link command: " + diagOutput;
			return false;
		}
		if (flavor == "elf") {
			linkArgStorage.push_back("-lstdc++");
			linkArgStorage.push_back("-lm");
		}
		else if (flavor == "macho") {
			linkArgStorage.push_back("-lc++");
		}
		else if (flavor == "coff") {
			for (const std::string& dir : GetBundledSysroot().lib)
				linkArgStorage.push_back("/libpath:" + dir);
		}

		bool anyBitcode = false;
		for (const std::string& o : objects)
			if (o.size() >= 3 && o.compare(o.size() - 3, 3, ".bc") == 0)
				anyBitcode = true;
		if (anyBitcode) {
			unsigned jobs = options.thinLtoJobs;
			if (jobs == 0)
				jobs = std::max(1u, std::thread::hardware_concurrency());
			const std::string level = std::to_string(std::max(0, options.ltoLevel));
			if (flavor == "coff") {
				linkArgStorage.push_back("/opt:lldlto=" + level);
				if (options.thinLto) {
					linkArgStorage.push_back("/opt:lldltojobs=" + std::to_string(jobs));
					if (!options.thinLtoCacheDir.empty())
						linkArgStorage.push_back("/lldltocache:" + options.thinLtoCacheDir);
				}
			}
			else if (flavor == "macho") {
				linkArgStorage.push_back("--lto-O" + level);
				if (options.thinLto) {
					linkArgStorage.push_back("--thinlto-jobs=" + std::to_string(jobs));
					if (!options.thinLtoCacheDir.empty()) {
						linkArgStorage.push_back("-cache_path_lto");
						linkArgStorage.push_back(options.thinLtoCacheDir);
					}
				}
			}
			else {
				linkArgStorage.push_back("--lto-O" + level);
				if (options.thinLto) {
					linkArgStorage.push_back("--thinlto-jobs=" + std::to_string(jobs));
					if (!options.thinLtoCacheDir.empty())
						linkArgStorage.push_back("--thinlto-cache-dir=" + options.thinLtoCacheDir);
				}
			}
		}

		for (const std::string& a : linkArgStorage)
			argv.push_back(a.c_str());

		std::string exeKey;
		if (options.cache && options.cache->Enabled() && !(debug && flavor == "coff")) {
			std::vector<std::string> parts;
			parts.push_back(std::string(bytevite::build::VERSION));
			parts.push_back(triple);
			parts.push_back(debug ? "g" : "");
			parts.push_back("lto" + std::to_string(std::max(0, options.ltoLevel))
							+ (options.thinLto ? "t" : ""));
			for (const char* arg : argv) {
				const std::string candidate(arg ? arg : "");
				if (candidate.empty())
					continue;
				std::error_code ec;
				if (candidate.front() == '-')
					continue;
				if (candidate == output.string())
					continue;
				if (!std::filesystem::exists(candidate, ec) || ec)
					continue;
				bool ok = false;
				const std::string digest = BuildCache::HashFile(candidate, ok);
				if (ok)
					parts.push_back(candidate + ":" + digest);
			}
			exeKey = BuildCache::CombineHashes(parts);
			std::filesystem::path cachedExe;
			if (!exeKey.empty() && options.cache->Find("exe", exeKey, ".bin", cachedExe)) {
				BYTEVITE_PROFILE_SCOPE("exe-cache-hit");
				std::error_code ec;
				std::filesystem::copy_file(
					cachedExe, output,
					std::filesystem::copy_options::overwrite_existing, ec);
				if (!ec) {
					std::filesystem::permissions(
						output,
						std::filesystem::perms::owner_exec
						| std::filesystem::perms::group_exec
						| std::filesystem::perms::others_exec,
						std::filesystem::perm_options::add,
						ec);
					return true;
				}
			}
		}

		std::string lldOut;
		llvm::raw_string_ostream lldStream(lldOut);
		bool ok = false;
		if (flavor == "elf")
			ok = lld::elf::link(argv, llvm::nulls(), lldStream, false, false);
		else if (flavor == "coff")
			ok = lld::coff::link(argv, llvm::nulls(), lldStream, false, false);
		else if (flavor == "macho")
			ok = lld::macho::link(argv, llvm::nulls(), lldStream, false, false);
		lld::CommonLinkerContext::destroy();
		if (!ok) {
			error = "in-process link failed: " + lldOut;
			if (flavor == "elf")
				error += "\nhint: static libraries are required (libc.a, libstdc++.a)."
				"\n  Fedora/RHEL: dnf install glibc-static libstdc++-static"
				"\n  Debian/Ubuntu: apt install build-essential";
			return false;
		}
		if (!exeKey.empty()) {
			std::string bytes;
			std::filesystem::path stored;
			if (ReadFileBytes(output, bytes)
				&& options.cache->Store("exe", exeKey, ".bin", bytes, stored)) {
			}
		}
		return true;
	}

	std::string ShimCacheKey(
		const std::string& shimSource,
		const std::filesystem::path& includeRoot,
		bool debug,
		int level,
		const std::string& triple)
	{
		std::vector<std::string> parts;
		parts.push_back(std::string(bytevite::build::VERSION));
		parts.push_back(triple);
		parts.push_back(debug ? "debug" : "release");
		parts.push_back("O" + std::to_string(std::max(0, level)));

		std::set<std::filesystem::path> files;
		std::deque<std::pair<std::filesystem::path, std::string>> pending;
		pending.emplace_back(std::filesystem::path(), shimSource);

		while (!pending.empty() && files.size() < 192) {
			const auto [baseDir, text] = pending.front();
			pending.pop_front();

			std::istringstream lines(text);
			std::string line;
			while (std::getline(lines, line)) {
				const std::size_t at = line.find("#include");
				if (at == std::string::npos)
					continue;
				const std::size_t open = line.find('"', at);
				if (open == std::string::npos)
					continue; // system header: covered by triple+version
				const std::size_t close = line.find('"', open + 1);
				if (close == std::string::npos)
					continue;
				std::string included = line.substr(open + 1, close - open - 1);

				std::filesystem::path candidate(included);
				if (candidate.is_absolute()) {
				}
				else if (!baseDir.empty()) {
					candidate = baseDir / candidate;
				}
				else {
					candidate = includeRoot / candidate;
				}

				std::error_code ec;
				if (!std::filesystem::exists(candidate, ec) || ec) {
					return {};
				}
				std::filesystem::path canonical = std::filesystem::weakly_canonical(candidate, ec);
				if (ec)
					canonical = candidate;
				if (files.insert(canonical).second) {
					std::ifstream in(canonical, std::ios::binary);
					std::stringstream buffer;
					buffer << in.rdbuf();
					pending.emplace_back(canonical.parent_path(), buffer.str());
				}
			}
		}

		parts.push_back(BuildCache::HashText(shimSource));
		std::vector<std::string> sorted;
		sorted.reserve(files.size());
		for (const auto& file : files)
			sorted.push_back(file.generic_string());
		for (const std::string& filePart : sorted) {
			const std::filesystem::path file(filePart);
			bool ok = false;
			const std::string digest = BuildCache::HashFile(file, ok);
			if (!ok)
				return {};
			parts.push_back(file.string() + ":" + digest);
		}
		return BuildCache::CombineHashes(parts);
	}

	bool ReadFileBytes(const std::filesystem::path& path, std::string& bytes)
	{
		std::ifstream in(path, std::ios::binary);
		if (!in)
			return false;
		std::stringstream buffer;
		buffer << in.rdbuf();
		bytes = buffer.str();
		return true;
	}

} // anonymous namespace

bool Backend::Link(
	const std::vector<std::string>& objects,
	const std::string& shim,
	const std::string& output,
	bool debug,
	const LinkOptions& options,
	std::string& error)
{
#ifdef _WIN32
	ApplyBundledSysroot();
#endif
#ifdef __APPLE__
	if (!ApplyMacSdk(error))
		return false;
#endif
	std::filesystem::path runtimeLib = FindRuntimeLibrary();
	if (runtimeLib.empty()) {
		namespace fs = std::filesystem;
		fs::path tried = GetInstallRoot()
			/ std::string(bytevite::build::INSTALLED_LIB_SUBDIR)
			/ std::string(bytevite::build::RUNTIME_LIB_FILENAME);
		error = "Bytevite runtime library '" + std::string(bytevite::build::RUNTIME_LIB_FILENAME)
			+ "' was not found at '" + tried.string() + "'";
		return false;
	}

	std::filesystem::path includeRoot = FindIncludeRoot();
	if (includeRoot.empty()) {
		error = "Bytevite native headers were not found under '"
			+ std::string(bytevite::build::INSTALLED_INCLUDE_SUBDIR) + "'";
		return false;
	}

	std::filesystem::path resourceDir = FindClangResourceDir();
	if (resourceDir.empty()) {
		error = "Clang resource directory not found under share/bytevite/clang-resource";
		return false;
	}

	const std::string triple = llvm::sys::getDefaultTargetTriple();

	std::filesystem::path shimObj;
	std::filesystem::path shimTemp;
	bool fromCache = false;
	std::string key;
	if (options.cache && options.cache->Enabled()) {
		BYTEVITE_PROFILE_SCOPE("shim-cache-key");
		key = ShimCacheKey(shim, includeRoot, debug, options.ltoLevel, triple);
		if (!key.empty() && options.cache->Find("shim", key, ".o", shimObj))
			fromCache = true;
	}
	if (!fromCache) {
		llvm::SmallString<256> temp;
		if (std::error_code failed = llvm::sys::fs::createTemporaryFile("bytevite-shim", "o", temp)) {
			error = "cannot create a temporary file: " + failed.message();
			return false;
		}
		shimTemp = temp.str().str();
		shimObj = shimTemp;
		BYTEVITE_PROFILE_SCOPE("shim-compile");
		if (!CompileShimInProcess(shim, includeRoot, resourceDir, triple, debug, options.ltoLevel, shimObj, error)) {
			std::error_code ignored;
			std::filesystem::remove(shimTemp, ignored);
			return false;
		}
		if (!key.empty() && options.cache && options.cache->Enabled()) {
			std::string bytes;
			std::filesystem::path stored;
			if (ReadFileBytes(shimObj, bytes)
				&& options.cache->Store("shim", key, ".o", bytes, stored)) {
				shimObj = stored;
			}
		}
	}

	std::vector<std::string> linkObjects = objects;
	linkObjects.push_back(shimObj.string());
	linkObjects.push_back(runtimeLib.string());

	bool ok;
	{
		BYTEVITE_PROFILE_SCOPE("link");
		ok = LinkInProcess(linkObjects, output, triple, debug, options, error);
	}
	if (!shimTemp.empty()) {
		std::error_code ignored;
		std::filesystem::remove(shimTemp, ignored);
	}
	return ok;
}

bool Backend::Run(const std::string& program, std::string& error)
{
	const std::optional<llvm::StringRef> redirects[] = { llvm::StringRef(""), llvm::StringRef(""), std::nullopt };
	const int code = llvm::sys::ExecuteAndWait(program, { program }, std::nullopt, redirects, 60, 0, &error);
	if (code != 0 && error.empty())
		error = "validation failed";
	return code == 0;
}
