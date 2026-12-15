'use strict';
const vscode = require('vscode');
const { format } = require('../core/formatter');
const { tokenize } = require('../core/lexer');
const { lineHunks } = require('../core/diff');

const splitLines = (s) => s.split(/\r?\n/);

/**
 * Turns diff hunks into small TextEdits. Same-size hunks become per-line edits trimmed to the part
 * that really changed (so `var pi:Int;` -> `var pi: Int;` is a one-character insert and a re-indent
 * only touches the leading whitespace); this keeps the caret exactly where the user left it.
 */
function toEdits(a, b, hunks, eol) {
  const edits = [];
  const P = (l, c) => new vscode.Position(l, c);
  for (const h of hunks) {
    const na = h.aEnd - h.aStart, nb = h.bEnd - h.bStart;
    if (na === nb) {
      for (let k = 0; k < na; k++) {
        const x = a[h.aStart + k], y = b[h.bStart + k];
        let p = 0;
        while (p < x.length && p < y.length && x[p] === y[p]) p++;
        let s = 0;
        while (s < x.length - p && s < y.length - p && x[x.length - 1 - s] === y[y.length - 1 - s]) s++;
        edits.push(vscode.TextEdit.replace(new vscode.Range(P(h.aStart + k, p), P(h.aStart + k, x.length - s)), y.slice(p, y.length - s)));
      }
    } else if (na === 0) {                                   // pure insertion
      const text = b.slice(h.bStart, h.bEnd).join(eol);
      if (h.aStart >= a.length) edits.push(vscode.TextEdit.insert(P(a.length - 1, a[a.length - 1].length), eol + text));
      else edits.push(vscode.TextEdit.insert(P(h.aStart, 0), text + eol));
    } else if (nb === 0) {                                   // pure deletion
      if (h.aEnd < a.length) edits.push(vscode.TextEdit.delete(new vscode.Range(P(h.aStart, 0), P(h.aEnd, 0))));
      else if (h.aStart > 0) edits.push(vscode.TextEdit.delete(new vscode.Range(P(h.aStart - 1, a[h.aStart - 1].length), P(h.aEnd - 1, a[h.aEnd - 1].length))));
      else edits.push(vscode.TextEdit.delete(new vscode.Range(P(0, 0), P(h.aEnd - 1, a[h.aEnd - 1].length))));
    } else {                                                 // lines added/removed and changed
      edits.push(vscode.TextEdit.replace(new vscode.Range(P(h.aStart, 0), P(h.aEnd - 1, a[h.aEnd - 1].length)), b.slice(h.bStart, h.bEnd).join(eol)));
    }
  }
  return edits;
}

const touches = (h, lo, hi) => Math.max(h.aEnd, h.aStart + 1) - 1 >= lo && h.aStart <= hi;

class Formatting {
  constructor(service) { this.service = service; }

  /** Formats the document text. `keepEnding` leaves a missing final newline alone (used while typing). */
  run(doc, options, keepEnding) {
    const text = doc.getText();
    let out = format(text, { tabSize: options.tabSize, insertSpaces: options.insertSpaces, maxBlankLines: this.service.cfg().get('format.maxBlankLines') });
    if (keepEnding && !/\n$/.test(text)) out = out.replace(/\r?\n$/, '');
    const eol = text.includes('\r\n') ? '\r\n' : '\n';
    return { text, out, eol };
  }

  /** Diff the formatter's output against the document and keep only the hunks `pick` accepts. */
  edits(doc, options, keepEnding, pick) {
    const { text, out, eol } = this.run(doc, options, keepEnding);
    if (out === text) return [];
    const a = splitLines(text), b = splitLines(out);
    const hunks = lineHunks(a, b).filter((h) => !pick || pick(h));
    return toEdits(a, b, hunks, eol);
  }

  provideDocumentFormattingEdits(doc, options) {
    return this.edits(doc, options, false, null);
  }

  /** Formats the whole file, then keeps only the changes that fall inside the selection. */
  provideDocumentRangeFormattingEdits(doc, range, options) {
    const last = range.end.character === 0 && range.end.line > range.start.line ? range.end.line - 1 : range.end.line;
    return this.edits(doc, options, true, (h) => touches(h, range.start.line, last));
  }

  /**
   * On-type formatting: VS Code calls this right after the user types `;` or `}`. We reformat only
   * the lines around the caret (or, for `}`, the whole block that was just closed), using minimal
   * edits so the caret never jumps. This is what turns `var pi:Int;` into `var pi: Int;` and pulls a
   * misindented `let arTwo` into line with `let arOne` the moment the `;` lands.
   */
  provideOnTypeFormattingEdits(doc, position, ch, options) {
    if (this.service.cfg().get('format.onType') === false) return [];
    let lo = Math.max(0, position.line - 2), hi = position.line + 2;
    if (ch === '}') {
      const open = matchingOpenLine(doc, position);
      if (open !== null) lo = Math.min(lo, open);
    }
    return this.edits(doc, options, true, (h) => touches(h, lo, hi));
  }
}

/** Line of the `{` that matches the `}` just typed before `position` (or null). */
function matchingOpenLine(doc, position) {
  const text = doc.getText();
  const end = doc.offsetAt(position);
  const toks = tokenize(text).tokens;
  let k = toks.findIndex((t) => t.type === '}' && t.end === end);
  if (k < 0) return null;
  let depth = 0;
  for (; k >= 0; k--) {
    if (toks[k].type === '}') depth++;
    else if (toks[k].type === '{' && --depth === 0) return doc.positionAt(toks[k].start).line;
  }
  return null;
}

function register(ctx, service) {
  const sel = { language: 'bytevite' };
  const f = new Formatting(service);
  ctx.subscriptions.push(
    vscode.languages.registerDocumentFormattingEditProvider(sel, f),
    vscode.languages.registerDocumentRangeFormattingEditProvider(sel, f),
    // Fire format-on-type when the user types `;` (end of statement) or `}` (end of block).
    vscode.languages.registerOnTypeFormattingEditProvider(sel, f, ';', '}'),
  );
}

module.exports = { register, Formatting, toEdits };
