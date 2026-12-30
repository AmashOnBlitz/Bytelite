#include <iostream>
#include <string_view>
#include "BuildInfo.h"
#include <algorithm>
#include <deque>
#include <filesystem>
#include <fstream>
#include "frontend/Lexer.h"
#include <sstream>
#include <vector>
#include <set>
#include <thread>
#include <atomic>
#include "frontend/Parser.h"
#include "semantic/TypeTable.h"
#include "diagnostics/Diagnostic.h"
#include "diagnostics/Profiling.h"
#include "SelfTest.h"
#include <memory>
#include <llvm/IR/Module.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/raw_ostream.h>
#include "runtime/NativeRegistry.h"
#include "semantic/FunctionTable.h"
#include "semantic/SemanticAnalyzer.h"
#include "stdlib/StdLib.h"
#include "stdlib/StdLibGen.h"
#include "backend/Backend.h"
#include "backend/BuildCache.h"
#include "backend/Shim.h"
#include "backend/CodeGen.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "welcome/WelcomeWindow.h"
#else
#include <unistd.h>
#include <limits.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

std::filesystem::path DefaultCacheDir();

namespace {
	using namespace bytevite::build;
	constexpr int EXITOK = 0;
	constexpr int EXITUSAGE = 64;
	constexpr int EXITDATAERR = 65;
	constexpr int EXITNOINPUT = 66;
	constexpr int EXITSOFTWARE = 70;
	constexpr std::uintmax_t kCacheCap = 2ull * 1024 * 1024 * 1024;

	std::filesystem::path GetExeDir()
	{
#ifdef _WIN32
		wchar_t buffer[MAX_PATH];
		GetModuleFileNameW(nullptr, buffer, MAX_PATH);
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
		if (len != -1) {
			buffer[len] = '\0';
			return std::filesystem::path(buffer).parent_path();
		}
		return std::filesystem::current_path();
#endif
	}

	std::string GetInstallDir()
	{
		std::filesystem::path exeDir = GetExeDir();
		std::filesystem::path installDir = exeDir / ".." / "share" / "bytevite";
		if (std::filesystem::exists(installDir))
			return std::filesystem::weakly_canonical(installDir).string();
		return "";
	}

	void printVersion() {
		std::cout << CLINAME << ' ' << VERSION << "\n";
	}


	void printHelp() {
		std::cout
			<< '\n'
			<< LANGUAGENAME << ' ' << VERSION << '\n'
			<< "A statically typed, compiled systems language.\n"
			<< '\n'
			<< "USAGE\n"
			<< "  " << CLINAME << " <command> [options]\n"
			<< '\n'
			<< "COMMANDS\n"
			<< "  build <file" << FILEEXTENSION << ">  Compile to native executable\n"
			<< "  --gen-stdlib [dir]        Write the stdlib .byt declaration files (default: ./stdlib)\n"
			<< "  --version, -v             Print version information\n"
			<< "  --help, -h                Display this help message\n"
			<< '\n'
			<< "BUILD OPTIONS\n"
			<< "  -o <path>                 Specify output executable path\n"
			<< "  -O0                       Disable optimizations\n"
			<< "  -O1                       Basic optimizations\n"
			<< "  -O2                       Full optimizations (default)\n"
			<< "  -O3                       Aggressive optimizations\n"
			<< "  -g                        Generate debug information\n"
			<< "  --emit-ir                 Emit LLVM IR instead of executable\n"
			<< "  --cache-dir <path>        Build cache directory (default: "
			<< DefaultCacheDir().generic_string() << ")\n"
			<< "  --no-cache                Do not read or write the build cache\n"
			<< "  --fresh                   Rebuild everything and replace the cached results\n"
			<< "  --thinlto                 Use ThinLTO (default with 4+ cores)\n"
			<< "  --full-lto                Use full LTO (default with fewer cores)\n"
			<< "  --gc-cache [MiB]          Collect cache garbage after the build (default limit 2048 MiB)\n"
			<< "  --profile[=opt]           Time an optimized build (cache and LTO as usual)\n"
			<< "  --profile=full            Time a full build: -O0, no cache, no LTO\n"
			<< '\n'
			<< "CACHE COMMANDS\n"
			<< "  --gc-cache [MiB] [--cache-dir <path>]   Collect build cache garbage\n"
			<< "  --clear-cache [--cache-dir <path>]      Delete every cached result\n"
			<< '\n'
			<< "DEVELOPER TOOLS\n"
			<< "  build <file.byt> --tokens  Dump the lexer tokens\n"
			<< "  build <file.byt> --ast     Dump the parsed AST\n"
			<< "  --expr \"<expression>\"      Parse and print one expression's AST\n"
			<< "  --types <Type>...          Look up type names\n"
			<< "  --selftest                 Run the built-in self-tests\n"
			<< '\n'
			<< "IMPORTS\n"
			<< "  import \"math\";             Built-in or installed standard library\n"
			<< "  import \"utils.byt\";        User module, relative to script\n"
			<< "  import cpp \"util.h\";       C++ header for native fn (angle brackets for system headers)\n"
			<< '\n'
			<< "NOTE\n"
			<< "  Run mode is not yet implemented.\n"
			<< "  Use '" << CLINAME << " build <file" << FILEEXTENSION
			<< ">' to compile.\n"
			<< '\n';
	}

	bool IsNumber(std::string_view text)
	{
		return !text.empty() && std::all_of(text.begin(), text.end(),
			[](char c) { return c >= '0' && c <= '9'; });
	}

	bool ReadFile(const std::string& path, std::string& out) {
		std::ifstream f(path, std::ios::binary);
		if (!f) return false;
		std::stringstream buff;
		buff << f.rdbuf();
		out = buff.str();
		if (out.size() >= 3 && out.compare(0, 3, "\xEF\xBB\xBF") == 0)
			out.erase(0, 3);
		return true;
	}

	bool IsNativeLibrary(NativeRegistry& natives, const std::string& name)
	{
		for (const NativeFunction& f : natives.Functions())
			if (f.library == name) return true;
		for (const NativeConstant& c : natives.Constants())
			if (c.library == name) return true;
		return false;
	}

	std::string ResolveModulePath(const std::string& importPath, const std::string& baseDir)
	{
		std::string installDir = GetInstallDir();
		std::filesystem::path candidate(importPath);
		if (candidate.has_extension()) {
			std::filesystem::path full = std::filesystem::path(baseDir) / candidate;
			if (std::filesystem::exists(full))
				return std::filesystem::weakly_canonical(full).string();

			std::filesystem::path installFull = std::filesystem::path(installDir) / candidate;
			if (std::filesystem::exists(installFull))
				return std::filesystem::weakly_canonical(installFull).string();
			return "";
		}

		std::filesystem::path withExt = std::filesystem::path(baseDir) / (importPath + ".byt");
		if (std::filesystem::exists(withExt))
			return std::filesystem::weakly_canonical(withExt).string();

		std::filesystem::path installWithExt = std::filesystem::path(installDir) / (importPath + ".byt");
		if (std::filesystem::exists(installWithExt))
			return std::filesystem::weakly_canonical(installWithExt).string();

		std::filesystem::path plain = std::filesystem::path(baseDir) / importPath;
		if (std::filesystem::exists(plain))
			return std::filesystem::weakly_canonical(plain).string();

		std::filesystem::path installPlain = std::filesystem::path(installDir) / importPath;
		if (std::filesystem::exists(installPlain))
			return std::filesystem::weakly_canonical(installPlain).string();

		return "";
	}

	std::string ResolveHybridPath(const std::string& name)
	{
		std::string installDir = GetInstallDir();
		if (installDir.empty() || name.empty())
			return "";
		if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos)
			return "";

		std::filesystem::path file = std::filesystem::path(installDir) / "stdlib" / name / (name + ".byt");
		if (std::filesystem::exists(file))
			return std::filesystem::weakly_canonical(file).string();
		return "";
	}

	std::string ResolveStdLibPath(const std::string& importPath)
	{
		std::string installDir = GetInstallDir();
		if (installDir.empty())
			return "";

		std::filesystem::path stdLibDir = std::filesystem::path(installDir) / "stdlib";
		std::filesystem::path candidates[] = {
			stdLibDir / (importPath + ".byt"),
			std::filesystem::path(installDir) / (importPath + ".byt")
		};
		for (const std::filesystem::path& candidate : candidates) {
			if (std::filesystem::exists(candidate))
				return std::filesystem::weakly_canonical(candidate).string();
		}
		return ResolveHybridPath(importPath);
	}

	void RejectMain(
		const std::vector<StatementPointer>& statements,
		const std::string& filePath,
		const std::string& entryPath,
		DiagnosticList& diags)
	{
		std::string entryName = std::filesystem::path(entryPath).filename().string();
		for (const auto& stmt : statements) {
			auto* fn = dynamic_cast<const FunctionStatement*>(stmt.get());
			if (!fn || fn->name != "main")
				continue;
			diags.Add(Stage::Semantic, filePath, fn->line, fn->column,
					  "'main' is not allowed in an imported file; only the file passed to the compiler ('"
					  + entryName + "') can have main. Remove it from this file or give it another name");
		}
	}

	struct ParsedModule {
		std::vector<StatementPointer> statements;
		bool ok = false;
		bool unreadable = false;
	};

	std::vector<std::string> ImportTargets(
		const std::vector<StatementPointer>& statements,
		NativeRegistry& natives,
		const std::string& baseDir)
	{
		std::vector<std::string> targets;
		for (const auto& stmt : statements) {
			auto* imp = dynamic_cast<const ImportStatement*>(stmt.get());
			if (!imp || imp->isCpp)
				continue;
			if (IsNativeLibrary(natives, imp->path))
				continue;
			std::filesystem::path importPath(imp->path);
			std::string resolved;
			if (importPath.extension() == ".byt")
				resolved = ResolveModulePath(imp->path, baseDir);
			else
				resolved = ResolveStdLibPath(imp->path);
			if (resolved.empty())
				continue;
			targets.push_back(std::filesystem::weakly_canonical(resolved).string());
		}
		return targets;
	}

	void ParseModuleFile(
		const std::string& path,
		const std::string& source,
		DiagnosticList& diags,
		ParsedModule& out)
	{
		diags.AddSource(path, source);

		Lexer lexer(source);
		std::vector<Token> tokens = lexer.Tokenize();
		const std::size_t lexErrors = lexer.errors().size();
		for (const auto& err : lexer.errors()) {
			diags.Add(Stage::Lexer, path, err.line, err.column, err.msg);
		}

		Parser parser(tokens, std::filesystem::path(path).filename().string());
		out.statements = parser.ParseProgram();
		const std::size_t parseErrors = parser.Errors().size();
		for (const auto& err : parser.Errors()) {
			diags.Add(Stage::Parser, path, err.line, err.column, err.msg);
		}

		out.ok = lexErrors == 0 && parseErrors == 0;
	}

	void DiscoverModules(
		const std::string& entryPath,
		const std::string& entrySource,
		NativeRegistry& natives,
		DiagnosticList& diags,
		std::map<std::string, ParsedModule>& parsed,
		std::map<std::string, std::vector<std::string>>& importGraph)
	{
		const std::string entryCanonical = std::filesystem::weakly_canonical(entryPath).string();
		std::set<std::string> seen{ entryCanonical };
		std::vector<std::string> wave{ entryCanonical };

		while (!wave.empty()) {
			std::vector<std::string> files;
			std::vector<std::string> sources;
			for (const std::string& file : wave) {
				std::string source;
				if (file == entryCanonical)
					source = entrySource;
				else if (!ReadFile(file, source)) {
					parsed[file].unreadable = true;
					continue;
				}
				files.push_back(file);
				sources.push_back(std::move(source));
			}

			std::vector<ParsedModule> results(files.size());
			std::vector<std::vector<std::string>> children(files.size());
			std::atomic<std::size_t> next(0);

			const auto worker = [&]() {
				for (;;) {
					const std::size_t index = next.fetch_add(1);
					if (index >= files.size())
						return;
					ParseModuleFile(files[index], sources[index], diags, results[index]);
					children[index] = ImportTargets(
						results[index].statements,
						natives,
						std::filesystem::path(files[index]).parent_path().string());
				}
			};

			unsigned jobs = std::thread::hardware_concurrency();
			if (jobs == 0)
				jobs = 1;
			jobs = std::min(jobs, static_cast<unsigned>(files.size()));
			if (jobs <= 1) {
				worker();
			}
			else {
				std::vector<std::thread> pool;
				pool.reserve(jobs);
				for (unsigned i = 0; i < jobs; i++)
					pool.emplace_back(worker);
				for (auto& thread : pool)
					thread.join();
			}

			for (std::size_t i = 0; i < files.size(); i++) {
				parsed[files[i]] = std::move(results[i]);
				importGraph[files[i]] = children[i];
			}

			std::vector<std::string> nextWave;
			for (const std::vector<std::string>& list : children) {
				for (const std::string& target : list) {
					if (seen.insert(target).second)
						nextWave.push_back(target);
				}
			}
			wave = std::move(nextWave);
		}
	}

	void AssembleModule(
		const std::string& filePath,
		NativeRegistry& natives,
		DiagnosticList& diags,
		std::map<std::string, ParsedModule>& parsed,
		std::vector<StatementPointer>& program,
		std::set<std::string>& visited,
		bool isEntry,
		const std::string& entryPath)
	{
		std::string canonical = std::filesystem::weakly_canonical(filePath).string();
		if (visited.count(canonical))
			return;
		visited.insert(canonical);

		auto found = parsed.find(canonical);
		if (found == parsed.end() || !found->second.ok)
			return;

		std::vector<StatementPointer> own = std::move(found->second.statements);

		if (!isEntry)
			RejectMain(own, filePath, entryPath, diags);

		std::string baseDir = std::filesystem::path(canonical).parent_path().string();

		std::vector<StatementPointer> entry;
		for (auto& stmt : own) {
			auto* imp = dynamic_cast<ImportStatement*>(stmt.get());
			if (!imp) {
				entry.push_back(std::move(stmt));
				continue;
			}

			if (imp->isCpp) {
				if (!imp->isSystemHeader) {
					std::filesystem::path header(imp->path);
					std::filesystem::path full = header.is_absolute() ? header : std::filesystem::path(baseDir) / header;
					if (std::filesystem::exists(full))
						imp->path = std::filesystem::weakly_canonical(full).generic_string();
					else
						diags.Add(Stage::Semantic, filePath, imp->line, imp->column,
								  "cannot find C++ header '" + imp->path + "'; no such file in " + baseDir
								  + " (system headers use angle brackets: import cpp <vector>;)");
				}
				entry.push_back(std::move(stmt));
				continue;
			}

			if (IsNativeLibrary(natives, imp->path)) {
				if (!ResolveHybridPath(imp->path).empty())
					diags.AddWarning(Stage::Semantic, filePath, imp->line, imp->column,
									 "'" + imp->path + "' is also a built-in library, so the hybrid library with that name is ignored; rename its folder");
				entry.push_back(std::move(stmt));
				continue;
			}

			std::filesystem::path importPath(imp->path);
			std::string resolved;
			if (importPath.extension() == ".byt") {
				resolved = ResolveModulePath(imp->path, baseDir);
			}
			else {
				resolved = ResolveStdLibPath(imp->path);
				if (resolved.empty()) {
					diags.Add(Stage::Semantic, filePath, imp->line, imp->column,
							  "user modules must use .byt extension: import \"" + imp->path + ".byt\"; (std libs like math use bare name)");
					imp->isUserModule = true;
					entry.push_back(std::move(stmt));
					continue;
				}
			}
			if (resolved.empty()) {
				std::string installDir = GetInstallDir();
				diags.Add(Stage::Semantic, filePath, imp->line, imp->column,
						  "cannot find module '" + imp->path + "'; no such file in " + baseDir + " or " + installDir);
				imp->isUserModule = true;
				entry.push_back(std::move(stmt));
				continue;
			}

			std::string canonicalTarget = std::filesystem::weakly_canonical(resolved).string();
			auto target = parsed.find(canonicalTarget);
			if (target == parsed.end() || target->second.unreadable) {
				diags.Add(Stage::Semantic, filePath, imp->line, imp->column,
						  "cannot open module file '" + resolved + "'");
				imp->isUserModule = true;
				entry.push_back(std::move(stmt));
				continue;
			}

			AssembleModule(resolved, natives, diags, parsed, program, visited, false, entryPath);

			imp->isUserModule = true;
			imp->path = std::filesystem::path(resolved).stem().string();
			entry.push_back(std::move(stmt));
		}

		for (auto& stmt : entry) {
			stmt->file = filePath;
			program.push_back(std::move(stmt));
		}
	}
}

[[nodiscard]]
int DumpTokens(const std::string& path) {
	std::string source;
	if (!ReadFile(path, source)) {
		std::cerr << "error: cannot open '" << path << "'\n";
		return EXITNOINPUT;
	}

	Lexer lexer(source);
	std::vector<Token> tokens = lexer.Tokenize();

	for (const auto& token : tokens) {
		std::cout << "[" << token.line << ":" << token.column << "] "
			<< token.lexeme << " | " << TokenTypeName(token.type) << "\n";
	}

	DiagnosticList diags;
	for (const auto& err : lexer.errors()) {
		diags.Add(Stage::Lexer, path, err.line, err.column, err.msg);
	}
	if (diags.HasErrors()) {
		diags.Print(std::cerr, source);
		return EXITDATAERR;
	}
	return EXITOK;
}

[[nodiscard]]
int PrintProgramAst(const std::string& path) {
	std::string source;
	if (!ReadFile(path, source)) {
		std::cerr << "error: cannot open '" << path << "'\n";
		return EXITNOINPUT;
	}

	DiagnosticList diags;

	Lexer lexer(source);
	std::vector<Token> tokens = lexer.Tokenize();
	for (const auto& err : lexer.errors()) {
		diags.Add(
			Stage::Lexer,
			path,
			err.line,
			err.column,
			err.msg
		);
	}
	if (diags.HasErrors()) {
		diags.Print(std::cerr, source);
		return EXITDATAERR;
	}

	Parser parser(tokens);
	auto program = parser.ParseProgram();
	for (const auto& err : parser.Errors()) {
		diags.Add(
			Stage::Parser,
			path,
			err.line,
			err.column,
			err.msg
		);
	}
	if (diags.HasErrors()) {
		diags.Print(std::cerr, source);
		return EXITDATAERR;
	}

	for (const auto& statement : program) {
		std::cout << statement->ToString() << "\n";
	}
	return EXITOK;
}
[[nodiscard]]
int PrintAst(const std::string& source) {
	DiagnosticList diags;

	Lexer lexer(source);
	std::vector<Token> tokens = lexer.Tokenize();
	for (const auto& err : lexer.errors()) {
		diags.Add
		(
			Stage::Lexer,
			"<expr>",
			err.line,
			err.column,
			err.msg
		);
	}
	if (diags.HasErrors()) {
		diags.Print(std::cerr, source);
		return EXITDATAERR;
	}

	Parser parser(tokens);
	ExpressionPointer tree = parser.ParseExpression();
	for (const auto& err : parser.Errors()) {
		diags.Add(
			Stage::Parser,
			"<expr>",
			err.line,
			err.column,
			err.msg
		);
	}
	if (diags.HasErrors() || !tree) {
		diags.Print(std::cerr, source);
		return EXITDATAERR;
	}

	std::cout << tree->ToString() << "\n";
	return EXITOK;
}
[[nodiscard]]
int DumpTypes(int argc, char* argv[])
{
	if (argc < 3) {
		std::cerr << "error: --types needs at least one type name\n";
		return EXITUSAGE;
	}

	TypeTable table;
	table.DeclareUser("Player", true);

	const Type* first = nullptr;
	for (int i = 2; i < argc; ++i) {
		std::string name = argv[i];
		const Type* type = table.Find(name);
		std::cout << name << " -> ";
		if (type)
			std::cout << type->name;
		else
			std::cout << "unknown type";
		std::cout << '\n';
		if (name == "Int[]" && !first)
			first = type;
	}

	const Type* second = table.Find("Int[]");
	std::cout << "\nInterning check: "
		<< (first == second ? "same pointer" : "different pointer")
		<< '\n';

	return EXITOK;
}

int GenerateStdLib(const std::string& directory)
{
	TypeTable types;
	NativeRegistry natives;
	RegisterStdLib(natives, types);

	std::vector<std::string> written;
	std::string error;
	if (!WriteStdLibFiles(natives, directory, written, error)) {
		std::cerr << "error: " << error << "\n";
		return EXITSOFTWARE;
	}
	for (const std::string& path : written)
		std::cout << "wrote " << path << "\n";
	return EXITOK;
}

struct BuildOptions {
	std::string output;
	bool emitIr = false;
	bool levelGiven = false;
	OptLevel level = OptLevel::O2;
	bool debug = false;
	std::string cacheDir;
	bool noCache = false;
	bool thinLto = false;
	bool fullLto = false;
	bool fresh = false;
	bool gcCache = false;
	std::uintmax_t cacheCap = kCacheCap;
	bool fullProfile = false;
};

bool RunFrontend(
	const std::string& path,
	const std::string& source,
	TypeTable& types,
	NativeRegistry& natives,
	FunctionTable& functions,
	DiagnosticList& diags,
	std::vector<StatementPointer>& program,
	std::map<std::string, std::vector<std::string>>& importGraph)
{
	RegisterStdLib(natives, types);

	std::map<std::string, ParsedModule> parsed;
	{
		BYTEVITE_PROFILE_SCOPE("parse");
		DiscoverModules(path, source, natives, diags, parsed, importGraph);
	}

	std::set<std::string> visited;
	AssembleModule(path, natives, diags, parsed, program, visited, true, path);
	if (diags.HasErrors())
		return false;

	SemanticAnalyzer analyzer(types, natives, functions, diags, path);
	analyzer.Analyze(program);
	return !diags.HasErrors();
}

[[nodiscard]]
int RunValidations(
	const std::string& path,
	const std::string& source,
	TypeTable& types,
	NativeRegistry& natives,
	std::vector<StatementPointer>& program,
	const BuildCache* cache)
{
	bool found = false;
	for (const auto& statement : program) {
		auto* function = dynamic_cast<const FunctionStatement*>(statement.get());
		if (function && function->isValidation)
			found = true;
	}
	if (!found)
		return EXITOK;

	DiagnosticList diags;
	CodeGen codegen(types, diags, path, false, true);
	if (!codegen.Generate(program)) {
		diags.Print(std::cerr, source);
		return EXITDATAERR;
	}
	std::unique_ptr<llvm::Module> module = codegen.TakeModule();

	Backend backend;
	std::string error;
	if (!backend.Initialize(*module, error)) {
		std::cerr << "error: " << error << "\n";
		return EXITSOFTWARE;
	}
	backend.Optimize(*module, OptLevel::O0);

	std::string shim;
	if (!GenerateShim(*module, natives, types, shim, error)) {
		std::cerr << "error: " << error << "\n";
		return EXITSOFTWARE;
	}

#ifdef _WIN32
	const char* suffix = "exe";
#else
	const char* suffix = "out";
#endif
	llvm::SmallString<256> temp;
	if (std::error_code failed = llvm::sys::fs::createTemporaryFile("bytevite-validate", suffix, temp)) {
		std::cerr << "error: cannot create a temporary file: " << failed.message() << "\n";
		return EXITSOFTWARE;
	}
	const std::string output = temp.str().str();
	const std::string object = output + ".o";

	LinkOptions validationLink;
	validationLink.cache = cache;
	const bool linked = backend.EmitObject(*module, object, error)
		&& backend.Link(std::vector<std::string>{ object }, shim, output, false, validationLink, error);
	const bool passed = linked && backend.Run(output, error);

	std::error_code ignored;
	std::filesystem::remove(object, ignored);
	std::filesystem::remove(output, ignored);

	if (!linked) {
		std::cerr << "error: " << error << "\n";
		return EXITSOFTWARE;
	}
	if (!passed) {
		std::cerr << "error: " << error << "\n";
		return EXITDATAERR;
	}
	return EXITOK;
}

std::filesystem::path DefaultCacheDir()
{
	if (const char* env = std::getenv("BYTEVITE_CACHE_DIR"))
		if (*env)
			return std::filesystem::path(env);
#ifdef _WIN32
	const char* local = std::getenv("LOCALAPPDATA");
	if (local && *local)
		return std::filesystem::path(local) / "bytevite" / "cache";
#else
	const char* xdg = std::getenv("XDG_CACHE_HOME");
	if (xdg && *xdg)
		return std::filesystem::path(xdg) / "bytevite";
	const char* home = std::getenv("HOME");
	if (home && *home)
		return std::filesystem::path(home) / ".cache" / "bytevite";
#ifdef __APPLE__
	return std::filesystem::path(home ? home : "") / "Library" / "Caches" / "bytevite";
#endif
#endif
	return {};
}

std::string SerializeType(const Type* type, int depth = 0)
{
	if (!type || depth > 16)
		return "?";
	switch (type->kind) {
	case TypeKind::Void: return "void";
	case TypeKind::Int: return "int";
	case TypeKind::Float: return "float";
	case TypeKind::Bool: return "bool";
	case TypeKind::String: return "str";
	case TypeKind::Null: return "null";
	case TypeKind::Error: return "err";
	case TypeKind::Array:
		return "arr(" + SerializeType(type->element, depth + 1) + ")";
	case TypeKind::Nullable:
		return "opt(" + SerializeType(type->element, depth + 1) + ")";
	case TypeKind::Function: {
		std::string text = "fn(";
		for (const Type* param : type->params)
			text += SerializeType(param, depth + 1) + ",";
		return text + ")->" + SerializeType(type->returnType, depth + 1);
	}
	case TypeKind::Enum: {
		std::string text = "enum " + type->name;
		if (type->isNative)
			text += "*";
		for (const EnumInfo& value : type->enumValues)
			text += " " + value.name + "=" + std::to_string(value.value);
		return text;
	}
	case TypeKind::Struct:
	case TypeKind::Class: {
		std::string text = (type->kind == TypeKind::Class ? "class " : "struct ") + type->name;
		if (type->isNative)
			text += "*";
		for (const FieldInfo& field : type->fields)
			text += " " + field.name + ":" + SerializeType(field.type, depth + 1)
				+ (field.isMutable ? "m" : "") + (field.isPrivate ? "p" : "");
		return text;
	}
	}
	return "?";
}

std::string SignatureSurface(
	FunctionTable& functions,
	TypeTable& types,
	const std::vector<StatementPointer>& program)
{
	std::vector<std::string> parts;
	for (const FunctionSymbol& function : functions.All()) {
		std::string text = function.mangled;
		for (std::size_t i = 0; i < function.params.size(); i++) {
			text += "|" + SerializeType(function.params[i]);
			if (i < function.paramRefs.size() && function.paramRefs[i])
				text += "r";
		}
		text += "|" + SerializeType(function.returnType);
		text += function.native ? "|n" : "|u";
		parts.push_back(text);
	}

	std::vector<std::string> sorted(parts.begin(), parts.end());
	std::sort(sorted.begin(), sorted.end());
	parts = sorted;
	parts.push_back("types");
	for (auto& statement : program) {
		auto* decl = dynamic_cast<const TypeDeclStatement*>(statement.get());
		if (!decl)
			continue;
		std::string text = SerializeType(types.Find(decl->name));
		parts.push_back(text);
	}
	parts.push_back("globals");
	for (auto& statement : program) {
		auto* var = dynamic_cast<const VarDeclStatement*>(statement.get());
		if (!var || !var->resolvedType)
			continue;
		parts.push_back(var->name + (var->isRef ? ":r:" : "::") + SerializeType(var->resolvedType));
	}
	return BuildCache::CombineHashes(parts);
}

std::vector<std::string> ModuleClosure(
	const std::string& file,
	const std::map<std::string, std::vector<std::string>>& importGraph)
{
	std::vector<std::string> closure;
	std::set<std::string> seen{ file };
	std::deque<std::string> queue{ file };
	while (!queue.empty()) {
		const std::string current = queue.front();
		queue.pop_front();
		auto found = importGraph.find(current);
		if (found == importGraph.end())
			continue;
		for (const std::string& imported : found->second) {
			if (seen.insert(imported).second) {
				closure.push_back(imported);
				queue.push_back(imported);
			}
		}
	}
	std::sort(closure.begin(), closure.end());
	return closure;
}

std::string ModuleCacheKey(
	const std::string& file,
	const std::map<std::string, std::vector<std::string>>& importGraph,
	const std::string& surface,
	bool debug,
	OptLevel level,
	bool thinLto)
{
	std::vector<std::string> parts;
	parts.push_back(std::string(bytevite::build::VERSION));
	parts.push_back(debug ? "g" : "");
	parts.push_back(thinLto ? "thin" : "");
	parts.push_back("O" + std::to_string(static_cast<int>(level)));
	parts.push_back("surface:" + surface);

	const std::string canonical = std::filesystem::weakly_canonical(file).string();
	bool ok = false;
	std::string own = BuildCache::HashFile(canonical, ok);
	if (!ok)
		return {};
	parts.push_back(canonical + ":" + own);

	for (const std::string& imported : ModuleClosure(canonical, importGraph)) {
		std::string digest = BuildCache::HashFile(imported, ok);
		if (!ok)
			return {};
		parts.push_back(imported + ":" + digest);
	}
	return BuildCache::CombineHashes(parts);
}

[[nodiscard]]
int BuildProgram(const std::string& path, int argc, char* argv[], int first)
{
	BuildOptions options;
	for (int i = first; i < argc; ++i) {
		std::string_view option = argv[i];
		if (option == "-o") {
			if (i + 1 >= argc) {
				std::cerr << "error: '-o' needs an output path\n";
				return EXITUSAGE;
			}
			options.output = argv[++i];
		}
		else if (option == "--emit-ir") {
			options.emitIr = true;
		}
		else if (option.size() == 3 && option.starts_with("-O") && option[2] >= '0' && option[2] <= '3') {
			options.level = static_cast<OptLevel>(option[2] - '0');
			options.levelGiven = true;
		}
		else if (option == "-g") {
			options.debug = true;
		}
		else if (option == "--profile" || option == "--profile=opt" || option == "--profile=full") {
			bytevite::profile::Enabled() = true;
			options.fullProfile = option == "--profile=full";
			bytevite::profile::Mode() = options.fullProfile ? "full" : "opt";
		}
		else if (option == "--fresh") {
			options.fresh = true;
		}
		else if (option == "--gc-cache") {
			options.gcCache = true;
			if (i + 1 < argc && IsNumber(argv[i + 1]))
				options.cacheCap = std::strtoull(argv[++i], nullptr, 10) * 1024 * 1024;
		}
		else if (option == "--cache-dir") {
			if (i + 1 >= argc || std::string_view(argv[i + 1]).starts_with("-")) {
				std::cerr << "error: '--cache-dir' needs a path\n";
				return EXITUSAGE;
			}
			options.cacheDir = argv[++i];
		}
		else if (option == "--no-cache") {
			options.noCache = true;
		}
		else if (option == "--thinlto") {
			options.thinLto = true;
		}
		else if (option == "--full-lto") {
			options.fullLto = true;
		}
		else {
			std::cerr << "error: unknown build option '" << option << "'\n";
			return EXITUSAGE;
		}
	}

	const bool cacheRequested = !options.cacheDir.empty() || options.fresh || options.gcCache;
	const bool ltoRequested = options.thinLto || options.fullLto;
	if (options.fullProfile) {
		if (cacheRequested || ltoRequested || (options.levelGiven && options.level != OptLevel::O0)) {
			std::cerr << "error: '--profile=full' cannot be combined with optimization, LTO or cache options\n";
			return EXITUSAGE;
		}
		options.level = OptLevel::O0;
		options.levelGiven = true;
		options.noCache = true;
	}
	if (options.noCache && cacheRequested) {
		std::cerr << "error: '--no-cache' cannot be combined with '--cache-dir', '--fresh' or '--gc-cache'\n";
		return EXITUSAGE;
	}
	if (options.thinLto && options.fullLto) {
		std::cerr << "error: choose either '--thinlto' or '--full-lto'\n";
		return EXITUSAGE;
	}
	if (ltoRequested && options.level == OptLevel::O0) {
		std::cerr << "error: LTO needs -O1 or higher\n";
		return EXITUSAGE;
	}

	std::string source;
	if (!ReadFile(path, source)) {
		std::cerr << "error: cannot open '" << path << "'\n";
		return EXITNOINPUT;
	}

	DiagnosticList diags;
	TypeTable types;
	NativeRegistry natives;
	FunctionTable functions;
	std::vector<StatementPointer> program;
	std::map<std::string, std::vector<std::string>> importGraph;
	{
		BYTEVITE_PROFILE_SCOPE("frontend");
		if (!RunFrontend(path, source, types, natives, functions, diags, program, importGraph)) {
			diags.Print(std::cerr, source);
			return EXITDATAERR;
		}
	}

	BuildCache cache(options.noCache
		? std::filesystem::path{}
		: (options.cacheDir.empty() ? DefaultCacheDir() : std::filesystem::path(options.cacheDir)),
		options.fresh);
	if (!options.noCache && !cache.Enabled())
		std::cerr << "note: no usable cache directory (set HOME or --cache-dir); building without a cache\n";

	{
		BYTEVITE_PROFILE_SCOPE("validate");
		const BuildCache* validationCache = cache.Enabled() ? &cache : nullptr;
		const int validated = RunValidations(path, source, types, natives, program, validationCache);
		if (validated != EXITOK)
			return validated;
	}

	if (options.emitIr) {
		CodeGen codegen(types, diags, path, options.debug);
		{
			BYTEVITE_PROFILE_SCOPE("codegen");
			if (!codegen.Generate(program)) {
				diags.Print(std::cerr, source);
				return EXITDATAERR;
			}
			if (!diags.Items().empty())
				diags.Print(std::cerr, source);
		}
		std::unique_ptr<llvm::Module> module = codegen.TakeModule();

		Backend backend;
		std::string error;
		if (!backend.Initialize(*module, error)) {
			std::cerr << "error: " << error << "\n";
			return EXITSOFTWARE;
		}
		OptLevel level = options.level;
		if (!options.levelGiven)
			level = OptLevel::O0;
		{
			BYTEVITE_PROFILE_SCOPE("optimize");
			backend.Optimize(*module, level);
		}
		module->print(llvm::outs(), nullptr);
		return EXITOK;
	}

	Backend backend;
	std::string error;
	const bool directObjects = options.level == OptLevel::O0;
	const bool thinLto = !directObjects
		&& (options.thinLto || (!options.fullLto && std::thread::hardware_concurrency() >= 4));

	std::vector<std::string> files = ProgramModuleFiles(program, path);
	std::map<std::string, std::string> keys;
	std::map<std::string, std::filesystem::path> cachedBc;
	std::set<std::string> skip;
	const std::string artifactExt = directObjects ? ".o" : ".bc";
	if (cache.Enabled()) {
		BYTEVITE_PROFILE_SCOPE("cache-lookup");
		std::vector<std::string> layout{ SignatureSurface(functions, types, program) };
		for (const std::string& file : files)
			layout.push_back(std::filesystem::weakly_canonical(file).string());
		const std::string surface = BuildCache::CombineHashes(layout);
		for (const std::string& file : files) {
			const std::string key = ModuleCacheKey(file, importGraph, surface, options.debug, options.level, thinLto);
			keys[file] = key;
			std::filesystem::path bc;
			std::filesystem::path nativesList;
			if (!key.empty() && cache.Find("module", key, artifactExt, bc)
				&& cache.Find("module", key, ".nat", nativesList)) {
				cachedBc[file] = bc;
				skip.insert(file);
			}
		}
	}

	std::vector<SplitModule> modules;
	{
		BYTEVITE_PROFILE_SCOPE("codegen");
		unsigned jobs = std::max(1u, std::thread::hardware_concurrency());
		if (const char* env = std::getenv("BYTEVITE_CODEGEN_JOBS"))
			if (*env)
				jobs = static_cast<unsigned>(std::max(1, std::atoi(env)));
		if (!GenerateModules(types, diags, program, path, options.debug, jobs, skip, modules, error)) {
			diags.Print(std::cerr, source);
			return EXITDATAERR;
		}
	}
	if (!diags.Items().empty())
		diags.Print(std::cerr, source);

	if (options.output.empty()) {
		std::filesystem::path derived(path);
#ifdef _WIN32
		derived.replace_extension(".exe");
#else
		derived.replace_extension("");
#endif
		if (derived == std::filesystem::path(path))
			derived += ".out";
		options.output = derived.string();
	}
#ifdef _WIN32
	else if (!std::filesystem::path(options.output).has_extension()) {
		options.output += ".exe";
	}
#endif

	std::error_code ignored;
	if (std::filesystem::equivalent(options.output, path, ignored)
		|| std::filesystem::path(options.output).extension() == FILEEXTENSION) {
		std::cerr << "error: '-o " << options.output << "' would overwrite a source file; choose another name\n";
		return EXITUSAGE;
	}

	std::set<std::string> nativeMangled;
	for (const NativeFunction& function : natives.Functions()) {
		if (function.isMethod)
			continue;
		const std::string mangled = MangleName(function.name, function.params);
		nativeMangled.insert(function.library.empty()
			? mangled
			: function.library + "__" + mangled);
	}

	std::vector<std::string> emittedObjects;
	if (directObjects) {
		BYTEVITE_PROFILE_SCOPE("emit-objects");
		std::vector<std::size_t> live;
		for (std::size_t i = 0; i < modules.size(); i++)
			if (modules[i].module)
				live.push_back(i);

		emittedObjects.resize(modules.size());
		std::atomic<std::size_t> next(0);
		std::atomic<bool> failed(false);
		std::string emitError;

		const auto worker = [&]() {
			Backend threadBackend;
			std::string err;
			for (;;) {
				const std::size_t n = next.fetch_add(1);
				if (n >= live.size() || failed.load())
					return;
				llvm::SmallString<256> temp;
				if (std::error_code fileFailed = llvm::sys::fs::createTemporaryFile("bytevite", "o", temp)) {
					err = "cannot create a temporary file: " + fileFailed.message();
				}
				else {
					const std::string tempPath = temp.str().str();
					if (!threadBackend.Initialize(*modules[live[n]].module, err)
						|| !threadBackend.EmitObject(*modules[live[n]].module, tempPath, err)) {
						std::error_code cleanup;
						std::filesystem::remove(tempPath, cleanup);
					}
					else {
						emittedObjects[live[n]] = tempPath;
					}
				}
				if (!err.empty() && !failed.exchange(true))
					emitError = err;
			}
		};

		unsigned jobs = std::thread::hardware_concurrency();
		if (jobs == 0)
			jobs = 1;
		jobs = std::min(jobs, static_cast<unsigned>(live.size() == 0 ? 1 : live.size()));
		if (jobs <= 1) {
			worker();
		}
		else {
			std::vector<std::thread> pool;
			pool.reserve(jobs);
			for (unsigned i = 0; i < jobs; i++)
				pool.emplace_back(worker);
			for (auto& thread : pool)
				thread.join();
		}
		if (failed.load()) {
			std::cerr << "error: " << (emitError.empty() ? "object emission failed" : emitError) << "\n";
			return EXITSOFTWARE;
		}
	}

	std::vector<std::string> objects;
	std::vector<std::filesystem::path> temps;
	std::set<std::string> usedNatives;
	for (std::size_t moduleIndex = 0; moduleIndex < modules.size(); moduleIndex++) {
		SplitModule& module = modules[moduleIndex];
		if (!module.module) {
			objects.push_back(cachedBc[module.file].string());
			std::filesystem::path nativesList = cachedBc[module.file];
			nativesList.replace_extension(".nat");
			std::ifstream in(nativesList);
			std::string name;
			while (in >> name)
				usedNatives.insert(name);
			continue;
		}

		if (!backend.Initialize(*module.module, error)) {
			std::cerr << "error: " << error << "\n";
			return EXITSOFTWARE;
		}

		if (!directObjects) {
			BYTEVITE_PROFILE_SCOPE("optimize");
			backend.Optimize(*module.module, options.level, true, thinLto);
		}

		std::string nativesText;
		for (const llvm::Function& function : *module.module) {
			if (function.isDeclaration() && nativeMangled.count(function.getName().str())) {
				usedNatives.insert(function.getName().str());
				nativesText += function.getName().str() + "\n";
			}
		}

		if (directObjects) {
			const std::string tempPath = emittedObjects[moduleIndex];
			if (cache.Enabled() && !keys[module.file].empty()) {
				std::string bytes;
				ReadFile(tempPath, bytes);
				std::filesystem::path stored;
				if (!cache.Store("module", keys[module.file], ".o", bytes, stored)) {
					std::cerr << "error: cannot write to the build cache at '" << cache.Root().string() << "'\n";
					return EXITSOFTWARE;
				}
				objects.push_back(stored.string());
				std::error_code cleanup;
				std::filesystem::remove(tempPath, cleanup);
				std::filesystem::path ignoredPath;
				cache.Store("module", keys[module.file], ".nat", nativesText, ignoredPath);
			}
			else {
				objects.push_back(tempPath);
				temps.push_back(tempPath);
			}
		}
		else {
			const std::string bytes = Backend::BitcodeBytes(*module.module, thinLto);
			if (cache.Enabled() && !keys[module.file].empty()) {
				std::filesystem::path stored;
				if (!cache.Store("module", keys[module.file], ".bc", bytes, stored)) {
					std::cerr << "error: cannot write to the build cache at '" << cache.Root().string() << "'\n";
					return EXITSOFTWARE;
				}
				objects.push_back(stored.string());
				std::filesystem::path ignoredPath;
				cache.Store("module", keys[module.file], ".nat", nativesText, ignoredPath);
			}
			else {
				llvm::SmallString<256> temp;
				if (std::error_code failed = llvm::sys::fs::createTemporaryFile("bytevite", "bc", temp)) {
					std::cerr << "error: cannot create a temporary file: " << failed.message() << "\n";
					return EXITSOFTWARE;
				}
				const std::string tempPath = temp.str().str();
				{
					std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
					out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
					if (!out) {
						std::cerr << "error: cannot write '" << tempPath << "'\n";
						return EXITSOFTWARE;
					}
				}
				objects.push_back(tempPath);
				temps.push_back(tempPath);
			}
		}
	}

	std::vector<const llvm::Module*> liveModules;
	for (SplitModule& module : modules)
		if (module.module)
			liveModules.push_back(module.module.get());

	std::string shim;
	{
		BYTEVITE_PROFILE_SCOPE("shim-generate");
		if (!GenerateShimMulti(liveModules, usedNatives, natives, types, shim, error)) {
			std::cerr << "error: " << error << "\n";
			return EXITSOFTWARE;
		}
	}

	LinkOptions linkOptions;
	linkOptions.ltoLevel = static_cast<int>(options.level);
	linkOptions.thinLto = thinLto;
	if (thinLto && cache.Enabled()) {
		linkOptions.thinLtoCacheDir = (cache.Root() / "thinlto").string();
		std::error_code ec;
		if (options.fresh)
			std::filesystem::remove_all(linkOptions.thinLtoCacheDir, ec);
		std::filesystem::create_directories(linkOptions.thinLtoCacheDir, ec);
	}
	linkOptions.cache = cache.Enabled() ? &cache : nullptr;

	const bool linked = backend.Link(objects, shim, options.output, options.debug, linkOptions, error);
	for (const std::filesystem::path& temp : temps) {
		std::error_code cleanup;
		std::filesystem::remove(temp, cleanup);
	}
	if (!linked) {
		std::cerr << "error: " << error << "\n";
		return EXITSOFTWARE;
	}

	if (cache.Enabled() && (options.gcCache || cache.Stores() > 0))
		cache.CollectGarbage(options.cacheCap);

	return EXITOK;
}

[[nodiscard]]
int ManageCache(int argc, char* argv[])
{
	const bool clear = std::string_view(argv[1]) == "--clear-cache";
	std::uintmax_t cap = kCacheCap;
	std::filesystem::path directory = DefaultCacheDir();
	for (int i = 2; i < argc; ++i) {
		std::string_view option = argv[i];
		if (option == "--cache-dir") {
			if (i + 1 >= argc || std::string_view(argv[i + 1]).starts_with("-")) {
				std::cerr << "error: '--cache-dir' needs a path\n";
				return EXITUSAGE;
			}
			directory = argv[++i];
		}
		else if (!clear && IsNumber(option)) {
			cap = std::strtoull(argv[i], nullptr, 10) * 1024 * 1024;
		}
		else if (clear && !option.empty() && !option.starts_with("-")) {
			directory = argv[i];
		}
		else {
			std::cerr << "error: unknown cache option '" << option << "'\n";
			return EXITUSAGE;
		}
	}

	BuildCache cache(directory);
	if (!cache.Enabled()) {
		std::cerr << "error: no cache directory (set HOME or --cache-dir)\n";
		return EXITUSAGE;
	}
	if (clear)
		cache.Clear();
	else
		cache.CollectGarbage(cap);
	std::cout << (clear ? "cleared " : "collected ") << cache.Root().string() << "\n";
	return EXITOK;
}

#ifdef _WIN32
int ShowWelcome() {
	bytevite::welcome::WelcomeInfo info;
	info.languageName = std::string(LANGUAGENAME);
	info.cliName = std::string(CLINAME);
	info.version = std::string(VERSION);
	info.fileExtension = std::string(FILEEXTENSION);
	info.binDir = GetExeDir();
	info.rootDir = std::filesystem::weakly_canonical(info.binDir / "..");
	return bytevite::welcome::Show(info);
}
#endif

int main(int argc, char* argv[]) {
	bytevite::profile::EnableFromEnvironment();
#ifdef _WIN32
	if (argc < 2 && bytevite::welcome::IsStandaloneLaunch()) {
		FreeConsole();
		return ShowWelcome();
	}
	if (argc == 2 && std::string_view(argv[1]) == "--welcome")
		return ShowWelcome();
#endif

	if (argc < 2) {
		std::cerr << "error: no input given\n\n";
		printHelp();
		return EXITUSAGE;
	}

	const std::string_view arg = argv[1];
	if (arg == "--version" || arg == "-v") {
		printVersion();
		return EXITOK;
	}
	if (arg == "--help" || arg == "-h") {
		printHelp();
		return EXITOK;
	}
	if (arg == "--expr") {
		if (argc < 3) {
			std::cerr << "error: --expr needs an expression in quotes\n";
			return EXITUSAGE;
		}
		return PrintAst(argv[2]);
	}
	if (arg == "--types") {
		return DumpTypes(argc, argv);
	}
	if (arg == "--selftest")
		return RunSelfTest();
	if (arg == "--gen-stdlib")
		return GenerateStdLib(argc > 2 ? argv[2] : "stdlib");
	if (arg == "--gc-cache" || arg == "--clear-cache")
		return ManageCache(argc, argv);

	if (arg.starts_with("-")) {
		std::cerr << "error: unknown option '" << arg << "'\n";
		return EXITUSAGE;
	}

	int iCmd = 2;
	std::string path(arg);
	if (arg == "build") {
		if (argc < 3) {
			std::cerr << "error: 'build' needs a script path\n";
			return EXITUSAGE;
		}
		path = argv[2];
		iCmd = 3;
	}
	if (argc > iCmd && std::string_view(argv[iCmd]) == "--tokens") {
		return DumpTokens(path);
	}
	if (argc > iCmd && std::string_view(argv[iCmd]) == "--ast") {
		return PrintProgramAst(path);
	}
	if (arg == "build") {
		const auto start = std::chrono::steady_clock::now();
		const int code = BuildProgram(path, argc, argv, iCmd);
		bytevite::profile::Add("total", std::chrono::steady_clock::now() - start);
		bytevite::profile::Report(std::cerr);
		return code;
	}
	std::cerr << "error: running scripts is not implemented yet (got '" << arg << "')\n";
	return EXITUSAGE;
}
