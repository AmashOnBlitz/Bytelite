'use strict';
/**
 * Everything you might want to tweak about the menu lives here: names, icons, colors, order.
 * Change a value, reload the window, done. No other file needs touching.
 */

/** Legacy color tokens. The panels now follow the active VS Code theme, so these are informational only. */
const THEME = {
  background: 'var(--vscode-editor-background)',
  card:       'rgba(255,255,255,0.07)',
  cardHover:  'rgba(255,255,255,0.15)',
  text:       '#f4f1ff',
  muted:      '#a9a3c9',
  accent:     '#ff5c9e',
  accent2:    '#2de2e6',
};

const TEXT = {
  menuTitle: 'Bytevite',
  menuTagline: 'Compile, run and inspect your .byt programs.',
  statusBar: '$(rocket) Bytevite',
  statusBarTooltip: 'Bytevite menu (Ctrl+Alt+M)',
  quickPickTitle: 'Bytevite',
  quickPickPlaceholder: 'What do you want to do?',
};

/**
 * The menu. `group` sections the buttons, `color` tints the button, `command` is any VS Code command id.
 * `needsEditor` hides the entry unless a Bytevite file is open.
 */
const MENU = [
  { id: 'run',      group: 'Build',   label: 'Build & Run',     icon: 'rocket',      codicon: 'play',          color: '#4dffa8', command: 'Bytevite.buildRun',  needsEditor: true, hint: 'Ctrl+Alt+R' },
  { id: 'stop',     group: 'Build',   label: 'Stop running program', icon: 'stop',   codicon: 'debug-stop',    color: '#ff6b6b', command: 'Bytevite.stop',      hint: 'Ctrl+Alt+.' },
  { id: 'build',    group: 'Build',   label: 'Build',           icon: 'hammer',      codicon: 'tools',         color: '#5cb8ff', command: 'Bytevite.build',     needsEditor: true, hint: 'Ctrl+Alt+B' },
  { id: 'options',  group: 'Build',   label: 'Build with options…', icon: 'gear',    codicon: 'settings-gear', color: '#c792ff', command: 'Bytevite.buildWith', needsEditor: true },
  { id: 'ir',       group: 'Build',   label: 'Emit LLVM IR',    icon: 'scroll',      codicon: 'file-code',     color: '#ffd23f', command: 'Bytevite.emitIr',    needsEditor: true },
  { id: 'check',    group: 'Inspect', label: 'Check with compiler', icon: 'check',   codicon: 'check',         color: '#4dffa8', command: 'Bytevite.checkFile', needsEditor: true },
  { id: 'tokens',   group: 'Inspect', label: 'Show tokens',     icon: 'tokens',      codicon: 'symbol-keyword', color: '#ff9f43', command: 'Bytevite.dumpTokens', needsEditor: true },
  { id: 'ast',      group: 'Inspect', label: 'Show AST',        icon: 'tree',        codicon: 'type-hierarchy', color: '#ff7ac6', command: 'Bytevite.dumpAst',   needsEditor: true },
  { id: 'new',      group: 'Create',  label: 'New file…',       icon: 'file',        codicon: 'new-file',      color: '#2de2e6', command: 'Bytevite.newFile' },
  { id: 'import',   group: 'Create',  label: 'Insert import…',  icon: 'package',     codicon: 'package',       color: '#ffd166', command: 'Bytevite.insertImport', needsEditor: true },
  { id: 'organize', group: 'Create',  label: 'Organize imports', icon: 'sort',       codicon: 'list-ordered',  color: '#80f0c0', command: 'Bytevite.organizeImports', needsEditor: true },
  { id: 'palette',  group: 'Colors',  label: 'Select palette…', icon: 'palette',     codicon: 'symbol-color',  color: '#ff5c9e', command: 'Bytevite.selectPalette' },
  { id: 'custom',   group: 'Colors',  label: 'Customize colors…', icon: 'brush',     codicon: 'paintcan',      color: '#ffb347', command: 'Bytevite.customizeColors' },
  { id: 'fontsize', group: 'Colors',  label: 'Editor font size…', icon: 'gear',      codicon: 'text-size',     color: '#ffd23f', command: 'Bytevite.setFontSize' },
  { id: 'reset',    group: 'Colors',  label: 'Reset colors',    icon: 'undo',        codicon: 'discard',       color: '#a9a3c9', command: 'Bytevite.resetColors' },
  { id: 'compiler', group: 'Setup',   label: 'Set compiler path…', icon: 'folder',   codicon: 'folder-opened', color: '#5cb8ff', command: 'Bytevite.setCompilerPath' },
  { id: 'spec',     group: 'Setup',   label: 'Language reference', icon: 'book',     codicon: 'book',          color: '#c792ff', command: 'Bytevite.openSpec' },
  { id: 'start',    group: 'Setup',   label: 'Get started',     icon: 'cap',         codicon: 'mortar-board',  color: '#2de2e6', command: 'Bytevite.openWalkthrough' },
  { id: 'restart',  group: 'Setup',   label: 'Restart analysis', icon: 'refresh',    codicon: 'refresh',       color: '#a9a3c9', command: 'Bytevite.restart' },
];

/** Emoji shown on the floating panel / Home buttons (VS Code webviews can't use codicons without extra files). */
const EMOJI = {
  rocket: '🚀', hammer: '🔨', gear: '⚙️', scroll: '📜', check: '✅', tokens: '🔤', tree: '🌳', file: '📄', package: '📦',
  sort: '🧹', palette: '🎨', brush: '🖌️', undo: '↩️', folder: '📂', book: '📖', cap: '🎓', refresh: '🔄',
};

/** Templates offered by "New File…". */
const TEMPLATES = {
  'Hello world': 'fn main() -> Void {\n    print("Hello, Bytevite!");\n}\n',
  'Empty file': '',
  'Math demo': 'import "math";\n\nfn main() -> Void {\n    print(math.sqrt(16.0));\n}\n',
  'Struct and class': 'struct Point {\n    var x: Int;\n    var y: Int;\n}\n\nclass Counter {\n    private var n: Int = 0;\n\n    fn init() {\n    }\n\n    fn bump() -> Int {\n        self.n += 1;\n        return self.n;\n    }\n}\n\nfn main() -> Void {\n    let p = Point(1, 2);\n    print(p.x + p.y);\n}\n',
};

/** Which docs open from "Language reference". */
const LINKS = { spec: 'docs/LANGUAGE_SPEC.md' };

module.exports = { THEME, TEXT, MENU, EMOJI, TEMPLATES, LINKS };
