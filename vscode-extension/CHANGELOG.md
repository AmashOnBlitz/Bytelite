# Changelog

## 1.5.2

- **Struct fields can no longer have an initial value.** `struct Vec { var y: Float = 0.5; }` is now
  an error (`struct-field-init`). The compiler ignores that `= value`, so the field really starts at
  its type's zero value (printing `0`, not `0.5`). The diagnostic says what the field will actually
  start as and offers a quick fix, *Remove the initial value of 'y'*. Set values at creation instead:
  `Vec { x: 1.0, y: 0.5 }` or `Vec(1.0, 0.5)`. Classes are unaffected.
- Hover docs for `struct`, `LANGUAGE_SPEC.md`, the README and the bundled samples/fixtures no longer
  show initialized struct fields; new fixture `test/fixtures/struct_field_init.byt`.

## 1.5.1

Fixes format-on-`;` and indent-aware clicking, which did not work in 1.5.0:

- **Root cause**: the on-type formatter was registered with a function that does not exist in the
  VS Code API (`registerDocumentOnTypeFormattingEditProvider`; the real one is
  `registerOnTypeFormattingEditProvider`, and the provider method is `provideOnTypeFormattingEdits`).
  That threw during activation, so nothing registered after formatting (including the click handler)
  ever ran. Features are now registered one by one, and any failure is logged to the *ByteLite*
  output channel instead of silently disabling the rest.
- **Format on `;` / `}`** now returns minimal edits (a one-character insert for `var pi:Int;` ->
  `var pi: Int;`, only the leading whitespace for a misindented `let arTwo`) instead of replacing the
  whole document, so the caret never jumps. It no longer appends a final newline while you type, and
  typing `}` re-indents the whole block you just closed.
- **Click on a blank line** inside a block now puts the caret at the correct indent (one level per
  enclosing `{`, honouring your tab/space settings). The padding is removed again if you click away
  without typing. Clicking in the leading whitespace of a code line still snaps to the first character.
- Range formatting and *Format Document* use the same minimal edits.
- New `test/editing_check.js`.

## 1.5.0

Editor polish — format-on-`;` and indent-aware clicking:

- **Format on `;` (and `}`)**: typing `;` at the end of a statement now auto-reformats the line you
  just finished (and a couple of neighbours, since wrapped expressions can span lines). This is what
  turns `var pi:Int;` into `var pi: Int;` and snaps a misindented `let arTwo` forward to line up
  with `let arOne` as soon as the `;` lands. `editor.formatOnType` is now on by default for `.byt`
  files (via `configurationDefaults`), and a new `bytelite.format.onType` toggle lets you turn it off
  without touching the VS Code-wide setting.
- **Indent-aware click**: clicking in the leading whitespace of an indented `.byt` line now places
  the caret at the first non-whitespace character instead of where the click landed. Clicks on
  actual code, drag selections, keyboard moves and blank lines are left alone. Gated by
  `bytelite.editor.smartIndentClick` (default on).

## 1.4.0

Nullable types, null-safe access, named initializers — the extension now mirrors the compiler's
latest surface:

- **`null` literal and `T?` types** are first-class: `null` is a constant in the grammar, `T?` and
  `T[]?` are valid type annotations, and the lexer tokenizes `??` and `?.` as single tokens (just
  like the compiler's lexer).
- **`??` (null-coalescing) and `?.` (null-safe member access)** are parsed, formatted, highlighted
  and offered as snippets. `a?.b` always yields `T?`; `a ?? b` requires compatible branches.
- **Named struct/class initializers** `Name { field: value, ... }`: partial init is valid (missing
  fields default to their type's zero value), and completion offers the still-unset field names.
  The constructor arity error is now `needs at most N value(s)`.
- **Default initialization** — `var x: Int;` (and Float/Bool/String) is now valid; the old
  "used before being assigned" diagnostic is gone.
- **Null narrowing** — inside `if (x != null) { ... }`, `x` is treated as plain `T` (and hover
  shows the narrowed type). `not (x == null)`, `a and b` and `a or b` narrow too.
- **Diagnostics**: `null-immutable` (let x = null), `nullable-member` / `nullable-call` (use `?.`),
  `class-no-init`, `missing-field`, `unknown-field`, `dup-field`, plus aligned wording for
  compound assignments (`operator '+=' cannot be applied to…`) and array literals
  (`an array of Int cannot hold a value of type String`).
- **Quick fixes**: `.` → `?.` on nullable receivers, `let` → `var` on null-immutable, add `fn init()`
  on class-no-init, and the old `unassigned` quick-fix was removed.
- **Hover, completion, signature help, formatter, outline** all understand `T?`, `?.`, `??`, `null`
  and named init. `print`/`write`/`toString` accept nullable arguments.
- New sample programs (`null_basic.byt`, `nullable_basic.byt`, `default_init.byt`,
  `named_struct_init.byt`) and a full set of diagnostic fixtures with an `EXPECT:` runner.

## 1.3.0

- The menu panel closes itself when you switch to a non-ByteLite file (e.g. `.txt`) or no `.byt` file is open, and opens again when you return to a `.byt` file.
- Friendly reminder every 3–4 switches between `.byt` files while the panel is closed; can be silenced (`bytelite.menu.suggest`).
- Preferences toggles in the panel and Home sidebar: *Remind me about this panel* and *Open automatically with .byt files*.
- The panel is created at its final slim size (no half-screen flash) and appears sooner after launch.

## 1.2.0

Everything from the pre-release iterations, rolled up:

- Redesigned Home sidebar and floating menu: theme-native colors, SVG icons, flat layout, Build & Run / Build buttons one per line, status rows (file, problems, last build, compiler path with a Change button).
- Slim floating panel (`bytelite.menu.panelWidth`, default 28%) that stays open after actions and opens automatically once per session when a .byt file is opened (`bytelite.menu.openOnFileOpen`).
- IR / tokens / AST open as tabs in the panel's editor group.
- Build & Run reuses a fresh executable and runs in one reusable, auto-cleared "ByteLite Run" terminal; all ByteLite tasks share one terminal (two terminals at most). New *Stop running program* command (Ctrl+Alt+.).
- Completions and library inserts keep the cursor inside `()`; `class` and `struct` snippets are minimal (class gets a basic `init`).
- Highlighting: distinct `${ }` interpolation colors, semantic colors for `self` and keyword families.
- New themes: ByteLite Midnight (dark) and ByteLite Paper (soft light); `.byt` files default to a larger editor font (`ByteLite: Set Editor Font Size…`).
- Visible text-field cursor in light themes.

## 1.0.0

- First release: language features, diagnostics, menu, build and run.
