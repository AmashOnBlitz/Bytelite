#pragma once
#include <iostream>
#include <setjmp.h>
#include <cstring>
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
#include "backend/runtime/Runtime.h"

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
						   types.Int())->name == "Function(Int, Int) -> Int", "function name");
	Check(types.FunctionOf({}, types.Void())->name == "Function() -> Void",
		  "empty function name");
	Check(types.Find("Function(Int) -> Void") != nullptr, "a Function type spelling resolves");
	Check(types.Find("Function(Int) -> Void") == types.FunctionOf({ types.Int() }, types.Void()),
		  "the same Function type is interned once");
	Check(types.Find("Function() -> Int") == types.FunctionOf({}, types.Int()),
		  "a Function type without parameters resolves");
	Check(types.Find("Function(Int) -> Nope") == nullptr, "a Function type with an unknown type is rejected");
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

static std::string AnalyzeErrors(
		const std::string& source,
		NativeRegistry& registry,
		TypeTable& types,
		FunctionTable& functions)
{
	RegisterStdLib(registry, types);
	DiagnosticList diags;
	Lexer lexer(source);
	std::vector<Token> tokens = lexer.Tokenize();
	Parser parser(tokens);
	std::vector<StatementPointer> program = parser.ParseProgram();
		if (!lexer.errors().empty() || !parser.Errors().empty())
				return "parse error";

	SemanticAnalyzer analyzer(types, registry, functions, diags, "test.byt");
	analyzer.Analyze(program);

		std::string text;
		for (const Diagnostic& item : diags.Items()) {
				if (item.isWarning) continue;
				if (!text.empty()) text += "\n";
				text += std::to_string(item.line) + ":" + std::to_string(item.column) + " " + item.message;
		}
		return text;
}

static bool AnalyzeSource(const std::string& source, NativeRegistry& registry, TypeTable& types, FunctionTable& functions)
{
		return AnalyzeErrors(source, registry, types, functions).empty();
}

static void TestReferences()
{
	{
		TypeTable types;
		Scope scope;
		Symbol value{ SymbolKind::Variable, "x", types.Int(), true, 1, 1 };
		Symbol reference{ SymbolKind::Parameter, "p", types.Int(), true, 2, 1 };
		reference.isRef = true;
		Check(scope.Declare(value), "a value variable declares");
		Check(scope.Declare(reference), "a reference parameter declares");
		Check(!scope.Lookup("x")->isRef, "a value variable is not a reference");
		Check(scope.Lookup("p")->isRef, "a reference parameter keeps its mode");
	}
	{
		NativeRegistry registry;
		TypeTable types;
		FunctionTable functions;
		Check(AnalyzeSource(
			"fn bump(ref x: Int) -> Void { x = x + 1; }\n"
			"fn main() -> Int { var a = 1; bump(a); return a; }\n",
			registry, types, functions), "a ref parameter analyzes");
	}
	{
		NativeRegistry registry;
		TypeTable types;
		FunctionTable functions;
		Check(!AnalyzeSource(
			"fn bump(ref x: Int) -> Void { x = x + 1; }\n"
			"fn main() -> Int { let a = 1; bump(a); return 0; }\n",
			registry, types, functions), "a ref parameter rejects an immutable variable");
	}
	{
		NativeRegistry registry;
		TypeTable types;
		FunctionTable functions;
		Check(!AnalyzeSource(
			"fn bump(ref x: Int) -> Void { x = x + 1; }\n"
			"fn main() -> Int { bump(1 + 1); return 0; }\n",
			registry, types, functions), "a ref parameter rejects a value");
	}
	{
		NativeRegistry registry;
		TypeTable types;
		FunctionTable functions;
		Check(AnalyzeSource(
			"fn run(cb: Function(value: Int) -> Int, value: Int) -> Int { return cb(value); }\n"
			"fn twice(x: Int) -> Int { return x * 2; }\n"
			"fn main() -> Int { return run(twice, 21); }\n",
			registry, types, functions), "a Function parameter analyzes");
	}
	{
		NativeRegistry registry;
		TypeTable types;
		FunctionTable functions;
		Check(!AnalyzeSource(
			"fn run(cb: Function(value: Int) -> Int) -> Int { return cb(1); }\n"
			"fn main() -> Int { return run(3); }\n",
			registry, types, functions), "a Function parameter rejects a value");
	}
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

static void TestErrors()
{
		{
				TypeTable types;
				Check(types.ErrorType() != types.Error(), "the built-in Error is not the internal error type");
				Check(types.Find("Error") == types.ErrorType(), "Find(\"Error\") returns the built-in Error");
				Check(types.ErrorType()->kind == TypeKind::Class, "Error is a Class");
				Check(types.ErrorType()->fields.size() == 1, "Error has a single field");
				Check(types.ErrorType()->fields[0].name == "message", "the Error field is message");
				Check(types.ErrorType()->fields[0].type == types.String(), "message is a String");
				Check(types.DeclareUser("Error", false) == nullptr, "Error can't be redeclared");
		}

		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeSource(
						"fn main() -> Int { try { throw \"disk on fire\"; } catch (e) { print(e.message); print(e); print(\"${e}\"); } finally { } return 0; }",
						registry, types, functions), "a thrown string converts to an Error");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeSource(
						"Struct NotFound { var message: String; var path: String; }\n"
						"fn main() -> Int { try { throw NotFound { message: \"missing\", path: \"/x\" }; } catch (e: NotFound) { print(e.message); print(e.path); print(e); } return 0; }",
						registry, types, functions), "a custom struct with message throws and prints");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeSource(
						"Class AuthError { var message: String; var code: Int; fn init(c: Int) { self.code = c; self.message = \"auth needed\"; } }\n"
						"fn main() -> Int { try { throw AuthError(401); } catch (e: AuthError) { print(\"${e.message}: ${e.code}\"); } catch (e) { print(e.message); } return 0; }",
						registry, types, functions), "a custom class with message throws and prints");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeSource(
						"Struct NotFound { var message: String; var path: String; }\n"
						"fn main() -> Int { try { throw NotFound { message: \"missing\", path: \"/x\" }; } catch (e: String) { print(e); } return 0; }",
						registry, types, functions), "catch (e: String) fetches the message of a custom error");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeSource(
						"fn main() -> Int { try { throw \"boom\"; } catch (e: Error) { print(e.message); } catch (e: String) { print(e); } return 0; }",
						registry, types, functions), "catch (e: Error) matches a converted string");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeSource(
						"fn show(e: Error) -> Void { print(e.message); }\n"
						"fn main() -> Int { try { throw \"boom\"; } catch (e) { var other: Error = e; show(other); } return 0; }",
						registry, types, functions), "Error works as a type");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeSource(
						"fn risky() -> Int { throw \"deep\"; }\n"
						"fn main() -> Int { try { risky(); } catch (e) { print(e.message); } finally { print(\"done\"); } return 0; }",
						registry, types, functions), "a throw propagates to the caller's try");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeSource(
						"fn main() -> Int { try { var x: Int = 1 / 0; print(x); } catch (e) { print(e.message); } return 0; }",
						registry, types, functions), "a runtime error is caught as an Error");
		}

		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeErrors(
						"Struct Bad { var code: Int; }\n"
						"fn main() -> Int { try { throw Bad { code: 1 }; } catch (e) { print(e.message); } return 0; }",
						registry, types, functions) ==
						"2:32 a thrown Bad needs a String field 'message'; print and catch (e: String) use it",
						"a thrown struct without message is an error");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeErrors(
						"fn main() -> Int { try { throw 42; } catch (e) { } return 0; }",
						registry, types, functions) ==
						"1:32 cannot throw a Int; an exception is a String or a Struct or a Class with a String field 'message'",
						"a thrown Int is an error");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(!AnalyzeSource(
						"fn main() -> Int { try { throw [1, 2]; } catch (e) { } return 0; }",
						registry, types, functions), "a thrown array is an error");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeErrors(
						"fn main() -> Int { try { } catch (e: Int) { } return 0; }",
						registry, types, functions) ==
						"1:28 catch type 'Int' is not an exception; an exception is a String or a Struct or a Class with a String field 'message'",
						"catch (e: Int) is an error");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeErrors(
						"Struct Bad { var code: Int; }\n"
						"fn main() -> Int { try { } catch (e: Bad) { } return 0; }",
						registry, types, functions) ==
						"2:28 catch type 'Bad' is not an exception; an exception is a String or a Struct or a Class with a String field 'message'",
						"a catch type without message is an error");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeErrors(
						"fn main() -> Int { try { throw \"x\"; } catch (e) { print(e.code); } return 0; }",
						registry, types, functions) ==
						"1:57 'Error' has no field 'code'",
						"the catch-all variable has no other fields");
		}
		{
				NativeRegistry registry;
				TypeTable types;
				FunctionTable functions;
				Check(AnalyzeErrors(
						"fn main() -> Int { try { throw noReturn(); } catch (e) { } return 0; }\n"
						"fn noReturn() -> Int { return 1; }",
						registry, types, functions).find("cannot throw a Int") != std::string::npos,
						"a call throws its result type");
		}
}

static void TestErrorRuntime()
{
		{
				BlString* text = MakeString("boom");
				void* buffer = bl_push_jump();
				if (setjmp(*(jmp_buf*)buffer) == 0)
						bl_throw_error(text);
				else
						bl_pop_frames(1);

				BlError* caught = bl_current_error();
				Check(caught != nullptr, "a thrown string becomes an Error");
				Check(caught && ToStd(caught->message) == "boom", "the Error carries the message");
				Check(bl_current_exception() == bl_current_error(), "a converted string throws the Error object itself");
				Check(bl_exception_matches("Error"), "a converted string matches catch (e: Error)");
				Check(!bl_exception_matches("MyType"), "a converted string does not match a custom type");
				Check(ToStd(bl_exception_text()) == "boom", "catch (e: String) fetches the message");
				bl_clear_exception();
				Check(bl_current_error() == nullptr, "clear removes the exception");
				Check(ToStd(bl_exception_text()).empty(), "no exception means empty text");
		}
		{
				struct AuthError { BlString* message; long long code; };
				AuthError object;
				object.message = MakeString("auth needed");
				object.code = 401;
				void* buffer = bl_push_jump();
				if (setjmp(*(jmp_buf*)buffer) == 0)
						bl_throw_value(&object, "AuthError", object.message);
				else
						bl_pop_frames(1);

				Check(bl_current_exception() == &object, "a typed catch binds the thrown object");
				Check(bl_current_error() != nullptr, "a custom throw builds an Error");
				Check(ToStd(bl_current_error()->message) == "auth needed", "the Error keeps the object's message");
				Check(bl_exception_matches("AuthError"), "the kind matches the type name");
				Check(!bl_exception_matches("Error"), "a custom throw is not the built-in Error");
				Check(ToStd(bl_exception_text()) == "auth needed", "catch (e: String) fetches the object's message");
				bl_clear_exception();
		}
		{
				struct NotFound { BlString* message; BlString* path; };
				NotFound value;
				value.message = MakeString("missing file");
				value.path = MakeString("/x");
				void* box = bl_alloc(sizeof(NotFound));
				std::memcpy(box, &value, sizeof(NotFound));
				void* buffer = bl_push_jump();
				if (setjmp(*(jmp_buf*)buffer) == 0)
						bl_throw_value(box, "NotFound", value.message);
				else
						bl_pop_frames(1);

				Check(bl_current_exception() == box, "a boxed struct catch binds the box");
				Check(ToStd(static_cast<NotFound*>(bl_current_exception())->path) == "/x", "the box keeps the struct");
				Check(ToStd(bl_current_error()->message) == "missing file", "the Error keeps the struct's message");
				bl_clear_exception();
		}
		{
				void* buffer = bl_push_jump();
				if (setjmp(*(jmp_buf*)buffer) == 0) {
						bl_line = 12;
						bl_panic("division by zero", bl_line);
				}
				else
						bl_pop_frames(1);

				Check(bl_current_error() != nullptr, "a runtime error becomes an Error");
				Check(ToStd(bl_current_error()->message) == "runtime error: division by zero", "the message keeps the runtime error text");
				Check(bl_exception_matches("Error"), "a runtime error matches catch (e: Error)");
				Check(bl_active_exception && bl_active_exception->line == 12, "the Error keeps the line");
				bl_clear_exception();
				bl_line = 0;
		}
		{
				BlString* inner = MakeString("inner");
				volatile int stage = 0;
				void* outerBuffer = bl_push_jump();
				if (setjmp(*(jmp_buf*)outerBuffer) == 0) {
						void* innerBuffer = bl_push_jump();
						if (setjmp(*(jmp_buf*)innerBuffer) == 0)
								bl_throw_error(inner);
						else {
								bl_pop_frames(1);
								stage = 1;
								bl_rethrow();
						}
				}
				else
						bl_pop_frames(1);

				Check(stage == 1, "the inner catch ran before the rethrow");
				Check(ToStd(bl_current_error()->message) == "inner", "the rethrown message survives");
				bl_clear_exception();
		}
}

int RunSelfTest()
{
	TestTypeTable();
	TestScope();
	TestReferences();
	TestStdLib();
	TestStdLibGen();
	TestUserNative();
		TestErrors();
		TestErrorRuntime();
	if (gFailures == 0) {
		std::cout << "ALL PASSED (" << gChecks << " checks)\n";
		return 0;
	}
	std::cout << gFailures << " of " << gChecks << " checks FAILED\n";
	return 1;
}