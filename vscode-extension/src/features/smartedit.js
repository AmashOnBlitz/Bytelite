'use strict';
/**
 * Indent-aware mouse click. When you click with the mouse in a `.byt` file the caret lands where
 * the code would actually be typed, not at column 0:
 *
 *  - Click in the leading whitespace of an indented line -> caret jumps to the first character.
 *  - Click on a blank line inside a block -> the line is given the correct indentation (one level
 *    per enclosing `{`, the same depth the formatter uses) and the caret sits at the end of it.
 *    That padding is removed again as soon as the caret leaves the line without typing anything,
 *    so no stray trailing whitespace is left behind.
 *
 * Clicks on real code, drag selections, keyboard moves and multi-cursor selections are left alone.
 */
const vscode = require('vscode');
const { tokenize } = require('../core/lexer');

function indentUnit(options) {
  const size = Number(options && options.tabSize) || 4;
  return options && options.insertSpaces === false ? '\t' : ' '.repeat(size);
}

/** Indentation a statement on `line` should have: one level per `{` still open above it. */
function expectedIndent(doc, line, options) {
  const upTo = doc.offsetAt(new vscode.Position(line, 0));
  let depth = 0;
  for (const t of tokenize(doc.getText()).tokens) {
    if (t.start >= upTo) break;
    if (t.type === '{') depth++;
    else if (t.type === '}') depth = Math.max(0, depth - 1);
  }
  return indentUnit(options).repeat(depth);
}

const NO_UNDO = { undoStopBefore: false, undoStopAfter: false };

class SmartEdit {
  constructor(service) {
    this.service = service;
    this.pad = null;            // { uri, line, text }: whitespace we added to a blank line
    this.busy = false;          // true while one of our own edits is being applied
    this.queue = Promise.resolve();
  }

  enqueue(fn) {
    this.queue = this.queue.then(fn).catch(() => {});
    return this.queue;
  }

  setCaret(editor, line, col) {
    const p = new vscode.Position(line, col);
    editor.selections = [new vscode.Selection(p, p)];
  }

  /** Called from extension.js on every selection change. */
  onSelectionChanged(e) {
    const editor = e.textEditor;
    const doc = editor.document;
    this.cleanup(editor, e.selections);

    if (this.service.cfg().get('editor.smartIndentClick') === false) return;
    // Only react to mouse clicks: keyboard and command moves would fight the user.
    if (e.kind !== vscode.TextEditorSelectionChangeKind.Mouse) return;
    if (doc.languageId !== 'bytelite') return;
    const selections = e.selections;
    if (!selections || selections.length !== 1) return;
    const sel = selections[0];
    if (!sel.isEmpty) return;                      // ignore drag-selections
    const line = sel.start.line;
    if (line < 0 || line >= doc.lineCount) return;
    const info = doc.lineAt(line);

    if (info.isEmptyOrWhitespace) { this.indentBlankLine(editor, line, info, sel.start.character); return; }

    const firstNonWs = info.firstNonWhitespaceCharacterIndex;
    if (firstNonWs === 0) return;                  // code starts at column 0, nothing to do
    if (sel.start.character <= firstNonWs) this.setCaret(editor, line, firstNonWs);
  }

  /** Blank line: give it the right indentation and put the caret after it. */
  indentBlankLine(editor, line, info, clickedCol) {
    const doc = editor.document;
    const want = expectedIndent(doc, line, editor.options);
    const have = info.text;
    if (have.length >= want.length) {              // already indented enough: just go to the end
      if (clickedCol !== have.length) this.setCaret(editor, line, have.length);
      return;
    }
    this.enqueue(async () => {
      // The document may have changed while we waited in the queue.
      if (line >= doc.lineCount || !doc.lineAt(line).isEmptyOrWhitespace || doc.lineAt(line).text.length >= want.length) return;
      this.busy = true;
      let ok = false;
      try { ok = await editor.edit((b) => b.replace(doc.lineAt(line).range, want), NO_UNDO); } finally { this.busy = false; }
      if (!ok) return;
      this.setCaret(editor, line, want.length);
      this.pad = { uri: doc.uri.toString(), line, text: want };
    });
  }

  /** Remove padding we added earlier once the caret has moved off that line and nothing was typed. */
  cleanup(editor, selections) {
    const pad = this.pad;
    if (!pad || this.busy) return;
    const target = vscode.window.visibleTextEditors.find((ed) => ed.document.uri.toString() === pad.uri);
    if (!target) { this.pad = null; return; }
    if (editor === target && selections.some((s) => s.active.line === pad.line)) return; // still on it
    this.pad = null;
    this.enqueue(async () => {
      const doc = target.document;
      if (pad.line >= doc.lineCount || doc.lineAt(pad.line).text !== pad.text) return;   // user typed: keep it
      this.busy = true;
      try { await target.edit((b) => b.replace(doc.lineAt(pad.line).range, ''), NO_UNDO); } finally { this.busy = false; }
    });
  }

  /** Any real edit to the padded document means the line is no longer ours to clean up. */
  onDocumentChanged(e) {
    if (this.busy || !this.pad) return;
    if (e.document.uri.toString() === this.pad.uri) this.pad = null;
  }
}

function register(ctx, service) {
  const smart = new SmartEdit(service);
  ctx.subscriptions.push(
    vscode.window.onDidChangeTextEditorSelection((e) => smart.onSelectionChanged(e)),
    vscode.workspace.onDidChangeTextDocument((e) => smart.onDocumentChanged(e)),
  );
}

module.exports = { register, SmartEdit, expectedIndent };
