# ByteVite for VS Code

Language support for **ByteVite** (`.byt`): vibrant highlighting, IntelliSense, live diagnostics, formatting, and
build / run through the real `bytevite` compiler.

## Features
- **Completion** for members, types, library functions (with auto-import) and paths inside `import "…"`. After `?.` on a nullable, after `.` on a `T?` (suggests `?.`), and inside `Name { … }` (offers fields not yet set, with `name: $1` snippets). `T?` is offered in type positions.
- **Hover**, **signature help**, **go to definition**, **find references**, **rename**, **highlights**. Hover shows the narrowed `T` inside `if (x != null) { … }`.
- **Outline**, workspace symbols, folding, clickable import paths.
- **Quick fixes**: `int` → `Int`, `&&` → `and`, add import, `let` → `var`, add `;`, `.` → `?.` on nullable receivers, add `fn init()` to a class, remove an initial value from a struct field, `let` → `var` on `let x = null`.
- **Code lenses** (Run, reference counts), **inlay hints**, **semantic tokens**, **formatter** (handles `??`, `?.`, `T?`, `Name { a: 1 }` — idempotent, tokens unchanged). Format-on-`;` snaps `var pi:Int;` → `var pi: Int;` and reindents misaligned lines automatically; indent-aware clicking places the caret at the first non-whitespace column when you click in leading whitespace.
- **Diagnostics** while you type, plus real compiler diagnostics on save (`bytevite build <file> --emit-ir`). Full coverage of nullable types (`null-immutable`, `nullable-member`, `nullable-call`, `class-no-init`, `missing-field`, `unknown-field`, `dup-field`), null narrowing, `??`/`?.` result types, ternary with null, partial struct init, default initialization, struct fields with an initial value (`struct-field-init`, with a quick fix to remove it), and the compiler's wording for compound assignments and array literals.
- **Menu**: floating panel (`Ctrl+Alt+M`), Home sidebar, Project Files and Standard Library trees, status bar item.

## Setup
Run **ByteVite: Set Compiler Path…** (or set `bytevite.compiler.path`). Everything except building works without it.

## Make the menu yours
Names, icons, colors, order and file templates all live in `src/config/ui.js`.
