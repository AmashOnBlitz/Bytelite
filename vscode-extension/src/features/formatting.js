'use strict';
const vscode = require('vscode');
const { format } = require('../core/formatter');

class Formatting {
  constructor(service) { this.service = service; }

  run(doc, options) {
    const text = doc.getText();
    const out = format(text, { tabSize: options.tabSize, insertSpaces: options.insertSpaces, maxBlankLines: this.service.cfg().get('format.maxBlankLines') });
    return { text, out };
  }

  provideDocumentFormattingEdits(doc, options) {
    const { text, out } = this.run(doc, options);
    if (out === text) return [];
    return [vscode.TextEdit.replace(new vscode.Range(doc.positionAt(0), doc.positionAt(text.length)), out)];
  }

  /** Formats the whole file, then keeps only the lines inside the selection (when the line count didn't change). */
  provideDocumentRangeFormattingEdits(doc, range, options) {
    const { text, out } = this.run(doc, options);
    if (out === text) return [];
    const a = text.split('\n'), b = out.split('\n');
    if (a.length !== b.length) return this.provideDocumentFormattingEdits(doc, options);
    const edits = [];
    for (let l = range.start.line; l <= range.end.line && l < a.length; l++) {
      if (a[l] !== b[l]) edits.push(vscode.TextEdit.replace(doc.lineAt(l).range, b[l].replace(/\r$/, '')));
    }
    return edits;
  }
}

function register(ctx, service) {
  const sel = { language: 'bytelite' };
  const f = new Formatting(service);
  ctx.subscriptions.push(
    vscode.languages.registerDocumentFormattingEditProvider(sel, f),
    vscode.languages.registerDocumentRangeFormattingEditProvider(sel, f),
  );
}

module.exports = { register, Formatting };
