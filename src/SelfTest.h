#pragma once
#include <iostream>
#include "semantic/Scope.h"
#include "semantic/TypeTable.h"
#include "runtime/NativeRegistry.h"
#include "stdlib/StdLib.h"
#include "stdlib/StdLibGen.h"
#include "frontend/Lexer.h"
#include "frontend/Parser.h"
#include "semantic/FunctionTable.h"
#include "semantic/SemanticAnalyzer.h"
#include "diagnostics/Diagnostic.h"

static int gChecks = 0;
static int gFailures = 0;
static void Check(bool condition, const char* what)
{
	gChecks++;
	if (!condition) {
		std::cout << "FAIL: " << what << "\n";
		gFailures++;
	}
}

static void TestTypeTable()
{
	TypeTable types;
	Check(types.Find("Int[]") == types.Find("Int[]"), "Int[] is interned");
	Check(types.ArrayOf(types.Int()) == types.Find("Int[]"),
		  "ArrayOf matches Find");
	Check(types.Find("Int[][]")->element == types.Find("Int[]"),
		  "nested array element");
	Check(types.FunctionOf({ types.Int(), types.Int() },
						   types.Int())->name == "(Int,Int)->Int", "function name");
	Check(types.FunctionOf({}, types.Void())->name == "()->Void",
		  "empty function name");
	Check(types.DeclareUser("Player", true) != nullptr,
		  "declare Player");
	Check(types.DeclareUser("Player", true) == nullptr,
		  "Player twice is rejected");
	Check(types.DeclareUser("Int", false) == nullptr,
		  "Int is reserved");
	Check(types.Find("int") == nullptr,
		  "lowercase int is unknown");
	Check(types.Find("Player[]")->element->kind == TypeKind::Class,
		  "Player[] element is a class");
}

static void TestScope()
{
	TypeTable types;
	Scope global;
	Check(global.Declare({ SymbolKind::Variable, "x", types.Int(), true, 1, 1 }),
		  "declare x");
	Check(!global.Declare(
		{ SymbolKind::Variable, "x", types.Int(), true, 2, 1 }),
		"x twice in one scope is rejected"
	);

	Scope inner(&global);
	Check(inner.Lookup("x") != nullptr, "inner sees outer x");
	Check(inner.LookupLocal("x") == nullptr, "x is not local to inner");
	Check(inner.Declare({ SymbolKind::Variable, "x",
						types.Float(), false, 3, 1 }), "shadowing is allowed");
	Check(inner.Lookup("x")->type == types.Float(), "inner x shadows outer x");
	Check(global.Lookup("x")->type == types.Int(), "outer x is untouched");
	Check(global.Lookup("nope") == nullptr, "unknown name");
}

static void TestStdLib()
{
	NativeRegistry registry;
	TypeTable types;
	RegisterStdLib(registry, types);

	const NativeFunction* sinFn = registry.FindExact(
		"math", "sin", { types.Float() });
	Check(sinFn != nullptr, "math.sin registered");
	Check(registry.FindExact("math", "abs", { types.Int() }) != nullptr,
		  "math.abs(int) registered");
	Check(registry.FindExact("math", "abs", { types.Float() }) != nullptr,
		  "math.abs(float) registered");
	Check(registry.FindConstant("math", "pi") != nullptr,
		  "math.pi registered");
	Value r = sinFn->impl({ Value::Float(3.14159265358979323846 / 2.0) });
	Check(r.IsFloat() && std::abs(r.AsFloat() - 1.0) < 1e-12,
		  "math.sin(pi/2) == 1");
}

static void TestStdLibGen()
{
	NativeRegistry registry;
	TypeTable types;
	RegisterStdLib(registry, types);

	for (const std::string& library : StdLibNames(registry)) {
		const std::string source = GenerateLibrarySource(registry, library);
		Lexer lexer(source);
		std::vector<Token> tokens = lexer.Tokenize();
		Parser parser(tokens);
		std::vector<StatementPointer> program = parser.ParseProgram();
		const std::string parses = "generated " + library + ".byt parses";
		Check(lexer.errors().empty() && parser.Errors().empty(), parses.c_str());

		std::size_t declared = 0;
		for (auto& statement : program) {
			auto* function = dynamic_cast<FunctionStatement*>(statement.get());
			if (function && function->isNative) declared++;
		}

		std::size_t expected = 0;
		for (const NativeFunction& f : registry.Functions()) {
			if (f.library == library && !f.isMethod && !f.returnType->isNative) expected++;
		}
		const std::string counts = "generated " + library + ".byt declares every native fn";
		Check(declared == expected, counts.c_str());
	}
}

static bool AnalyzeSource(const std::string& source, NativeRegistry& registry, TypeTable& types, FunctionTable& functions)
{
	RegisterStdLib(registry, types);
	DiagnosticList diags;
	Lexer lexer(source);
	std::vector<Token> tokens = lexer.Tokenize();
	Parser parser(tokens);
	std::vector<StatementPointer> program = parser.ParseProgram();
	if (!lexer.errors().empty() || !parser.Errors().empty()) return false;

	SemanticAnalyzer analyzer(types, registry, functions, diags, "test.byt");
	analyzer.Analyze(program);
	return !diags.HasErrors();
}

static void TestUserNative()
{
	{
		NativeRegistry registry;
		TypeTable types;
		FunctionTable functions;
		Check(AnalyzeSource(
			"import cpp <cmath>;\nnative fn cbrt(a: Float) -> Float;\nfn main() -> Int { print(cbrt(27.0)); return 0; }\n",
			registry, types, functions), "native fn with import cpp analyzes");
		const NativeFunction* native = registry.FindExact("", "cbrt", { types.Float() });
		Check(native != nullptr, "user native lands in the registry");
		Check(native && native->cppHeader == "<cmath>", "user native keeps its header");
		Check(native && native->cppCall == "cbrt", "user native calls the C++ name");
	}
	{
		NativeRegistry registry;
		TypeTable types;
		FunctionTable functions;
		Check(!AnalyzeSource(
			"native fn cbrt(a: Float) -> Float;\nfn main() -> Int { return 0; }\n",
			registry, types, functions), "native fn without import cpp is an error");
	}
	{
		NativeRegistry registry;
		TypeTable types;
		FunctionTable functions;
		Check(!AnalyzeSource(
			"import cpp <vector>;\nnative fn bad(a: Int[]) -> Int;\nfn main() -> Int { return 0; }\n",
			registry, types, functions), "native fn with an array parameter is an error");
	}
}

int RunSelfTest()
{
	TestTypeTable();
	TestScope();
	TestStdLib();
	TestStdLibGen();
	TestUserNative();
	if (gFailures == 0) {
		std::cout << "ALL PASSED (" << gChecks << " checks)\n";
		return 0;
	}
	std::cout << gFailures << " of " << gChecks << " checks FAILED\n";
	return 1;
}