# Changelog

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

## 1.1.0

- Added nullable types (`Int?`, `String?`), null coalescing (`??`), null-safe access (`?.`), named struct initialization, and flow-sensitive null checks.

## 1.0.0

- First release: language features, diagnostics, menu, build and run.
