# ByteLite for VS Code

Language support for **ByteLite** (`.byt`): vibrant highlighting, IntelliSense, live diagnostics, formatting, and
build / run through the real `bytelite` compiler.

## Features
- **Completion** for members, types, library functions (with auto-import) and paths inside `import "…"`.
- **Hover**, **signature help**, **go to definition**, **find references**, **rename**, **highlights**.
- **Outline**, workspace symbols, folding, clickable import paths.
- **Quick fixes**: `int` → `Int`, `&&` → `and`, add import, `let` → `var`, add `;`.
- **Code lenses** (Run, reference counts), **inlay hints**, **semantic tokens**, **formatter**.
- **Diagnostics** while you type, plus real compiler diagnostics on save (`bytelite build <file> --emit-ir`).
- **Menu**: floating panel (`Ctrl+Alt+M`), Home sidebar, Project Files and Standard Library trees, status bar item.

## Setup
Run **ByteLite: Set Compiler Path…** (or set `bytelite.compiler.path`). Everything except building works without it.

## Make the menu yours
Names, icons, colors, order and file templates all live in `src/config/ui.js`.
