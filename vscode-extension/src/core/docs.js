'use strict';
/** Hover/completion documentation for keywords, types and operators. */

const KEYWORDS = {
  let: { detail: 'immutable variable', doc: 'Declares a variable that **cannot be reassigned**. It must be initialized.', example: 'let name = "Amash";\nlet age: Int = 16;' },
  var: { detail: 'mutable variable', doc: 'Declares a variable that can be reassigned (but never to a different type). With an explicit type the initializer may be left out — it must then be assigned before use.', example: 'var score = 0;\nvar total: Int;\ntotal = 5;' },
  fn: { detail: 'function', doc: 'Declares a function. Parameters need types and the return type is mandatory (`Void` for none). Functions live at the top level and may be overloaded.', example: 'fn add(a: Int, b: Int) -> Int {\n    return a + b;\n}' },
  if: { detail: 'condition', doc: 'Runs a block when the condition is `true`. Parentheses are required and the condition must be `Bool`.', example: 'if (age >= 18) {\n    print("Adult");\n} else {\n    print("Child");\n}' },
  else: { detail: 'alternative branch', doc: 'Runs when the preceding `if` condition was false. Belongs to the nearest `if` without an `else`.', example: 'else if (x > 0) { ... } else { ... }' },
  for: { detail: 'loop', doc: 'Two forms: range loop `for (var i in 0..10)` (**inclusive** at both ends) and C-style `for (var i = 0; i < 10; i++)`.', example: 'for (var i in 1..5) print(i);' },
  while: { detail: 'loop', doc: 'Repeats while the condition is true. Parentheses required. Without braces only the next statement is the body.', example: 'while (count < 10) {\n    count++;\n}' },
  in: { detail: 'range loop keyword', doc: 'Used in `for (var i in a..b)` to iterate an inclusive range.', example: 'for (var i in 0..10) { }' },
  break: { detail: 'loop control', doc: 'Leaves the innermost loop immediately.', example: 'if (i == 7) break;' },
  continue: { detail: 'loop control', doc: 'Skips to the next iteration of the innermost loop.', example: 'if (i == 3) continue;' },
  return: { detail: 'function exit', doc: 'Leaves the function. `return;` in `Void` functions, `return value;` otherwise.', example: 'return a + b;' },
  import: { detail: 'import a library', doc: 'Makes another library visible. Std libraries use a bare name (`"math"`, `"random"`); your own files must include `.byt`.', example: 'import "math";\nimport "helpers.byt";' },
  native: { detail: 'native function', doc: 'Declares a function whose body is written in C++. Only allowed in std modules / C++ interop.', example: 'native fn sqrt(x: Float) -> Float;' },
  as: { detail: 'cast', doc: 'Explicit conversion between `Int` and `Float`. `3.9 as Int` is `3` (truncates). `as` binds tighter than `* /`.', example: 'var n = 3.9 as Int;\nvar f = 5 as Float;' },
  struct: { detail: 'value type', doc: 'A value type: copied on assignment. Has a memberwise constructor. Fields use `let`/`var`. **Structs cannot have methods** — use a `class`. **Struct fields cannot have initial values** (`var y: Float = 0.5;` is an error): an unset field starts at its type\'s zero value (`0`, `0.0`, `false`, `""`, `null`), so give values when you create the struct, e.g. `Vec { x: 1.0, y: 0.5 }`.', example: 'struct Vec {\n    var x: Float;\n    var y: Float;\n}\n\nvar v = Vec { x: 1.0, y: 0.5 };' },
  class: { detail: 'reference type', doc: 'A reference type: shared on assignment. The constructor is `fn init(...)`. Methods get an implicit `self`.', example: 'class Player {\n    var name: String;\n    fn init(name: String) {\n        self.name = name;\n    }\n}' },
  self: { detail: 'current object', doc: 'The object a method is running on. Implicit first parameter of every method.', example: 'self.score += points;' },
  operator: { detail: 'operator overload', doc: 'Overloads an operator for your own types: `+ - * / %  == < > <= >=`, unary `-`, and `[]`. At least one operand must be a user type. `!=` and `+=` etc. are derived.', example: 'fn operator+(a: Vec, b: Vec) -> Vec {\n    return Vec(a.x + b.x, a.y + b.y);\n}' },
  private: { detail: 'access modifier', doc: 'Marks a field or method as usable only inside its own class.', example: 'private var secret: Int = 7;' },
  true: { detail: 'Bool literal', doc: 'The boolean value `true`.' },
  false: { detail: 'Bool literal', doc: 'The boolean value `false`.' },
  null: { detail: 'null literal', doc: 'The null value. Only assignable to a **nullable** type (`T?`) or to `var` with no type. Use `?.` and `??` to work safely with nullable values.', example: 'var name: String? = null;\nlet x = name ?? "anonymous";' },
  and: { detail: 'logical and', doc: 'Logical AND (short-circuit). Use `and` — **not** `&&`.', example: 'if (a > 0 and b > 0) { }' },
  or: { detail: 'logical or', doc: 'Logical OR (short-circuit). Use `or` — **not** `||`.', example: 'if (a == 0 or b == 0) { }' },
  not: { detail: 'logical not', doc: 'Logical negation. Use `not` — **not** `!`.', example: 'if (not done) { }' },
};

const TYPES = {
  Int: { doc: '64-bit signed integer. `7 / 2` is `3` (integer division). Overflow and division by zero are runtime errors.', default: '0' },
  Float: { doc: '64-bit floating point number. An `Int` is widened to `Float` automatically.', default: '0.0' },
  Bool: { doc: '`true` or `false`. Never converts to or from numbers — `if (1)` is an error.', default: 'false' },
  String: { doc: 'Text. `+` joins two Strings; use `"${x}"` to mix in other values. Supports escapes `\\n \\t \\r \\0 \\\\ \\" \\$`.', default: '""' },
  Void: { doc: '"No value". Only valid as a function return type.' },
};

const OPERATORS = {
  '->': 'Introduces a function\'s return type: `fn f() -> Int`.',
  '..': 'Inclusive range in a loop: `for (var i in 0..10)` runs 0 through 10.',
  '?': 'Ternary operator `cond ? a : b`. Lowest precedence; nests to the right. Also used as the nullable type suffix: `T?` is a `T` that can be `null`.',
  '?.': 'Null-safe member access. `a?.b` evaluates to `a.b` when `a` is not null, otherwise to `null`. The result type is always `T?`.',
  '??': 'Null-coalescing. `a ?? b` is `a` when `a` is not null, otherwise `b`. Both branches must have compatible types.',
  '++': 'Increments a variable by one (statement only).',
  '--': 'Decrements a variable by one (statement only).',
  '+=': 'Adds and assigns. Also works on user types that define `operator+`.',
  '-=': 'Subtracts and assigns.',
  '*=': 'Multiplies and assigns.',
  '/=': 'Divides and assigns. Integer division for `Int`.',
  '%': 'Remainder. `Int % Int` → `Int`.',
  '==': 'Equality. For your own types, define `operator==`.',
  '!=': 'Inequality (derived from `==`).',
};

module.exports = { KEYWORDS, TYPES, OPERATORS };
