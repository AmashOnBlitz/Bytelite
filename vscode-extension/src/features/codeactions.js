'use strict';
/** Quick fixes (int -> Int, && -> and, add import, let -> var, add ;) and Organize Imports. */
const vscode = require('vscode');
const { LIBRARY_NAMES } = require('../core/stdlib');

const QF = vscode.CodeActionKind.QuickFix;

function importEdit(doc, an, lib) {
  const last = [...an.decls.imports].pop();
  const line = `import "${lib}";`;
  if (last) {
    const p = an.lineMap.position(last.end);
    return vscode.TextEdit.insert(new vscode.Position(p.line, an.lineMap.lineEnd(p.line)), `\n${line}`);
  }
  return vscode.TextEdit.insert(new vscode.Position(0, 0), `${line}\n\n`);
}

/** Edits that sort, de-duplicate and prune the import block (or null if there's nothing to do). */
function organizeEdits(doc, an) {
  const imps = an.decls.imports;
  if (!imps.length) return null;
  const lm = an.lineMap;
  const unused = new Set(an.diagnostics.filter((d) => d.code === 'unused-import').map((d) => d.start));
  const seen = new Set();
  const keep = [];
  for (const i of imps) {
    if (unused.has(i.start) || seen.has(i.path)) continue;
    seen.add(i.path); keep.push(i);
  }
  keep.sort((a, b) => {
    const la = LIBRARY_NAMES.includes(a.path), lb = LIBRARY_NAMES.includes(b.path);
    return la !== lb ? (la ? -1 : 1) : a.path.localeCompare(b.path);
  });
  const first = imps[0], last = imps[imps.length - 1];
  const between = an.decls.order.filter((s) => s.start > first.start && s.end < last.end);
  const comments = an.parsed.comments.some((c) => c.start > first.start && c.end < last.end);
  const body = an.parsed.ast.body.filter((n) => n.kind !== 'Import' && n.start > first.start && n.end < last.end);
  if (between.length || comments || body.length) return null;
  const text = keep.map((i) => `import "${i.path}";`).join('\n');
  const range = new vscode.Range(lm.position(first.start).line, 0, lm.position(last.end).line, lm.lineEnd(lm.position(last.end).line) - lm.lineStart(lm.position(last.end).line));
  if (doc.getText(range) === text) return null;
  return vscode.TextEdit.replace(range, text);
}

class CodeActions {
  constructor(service) { this.service = service; }

  provideCodeActions(doc, range, context) {
    const svc = this.service;
    const an = svc.analysis(doc);
    const lo = doc.offsetAt(range.start), hi = doc.offsetAt(range.end);
    const out = [];
    const make = (title, preferred, fn) => {
      const a = new vscode.CodeAction(title, QF);
      a.edit = new vscode.WorkspaceEdit(); fn(a.edit);
      a.isPreferred = !!preferred;
      out.push(a);
      return a;
    };
    const R = (s, e) => svc.range(an, s, e);

    for (const d of an.diagnostics) {
      if (d.end < lo || d.start > hi) continue;
      const dd = d.data || {};
      const suggest = dd.suggest || (/did you mean '([^']+)'/.exec(d.message) || [])[1];
      switch (d.code) {
        case 'unknown-type': case 'unknown-name': case 'unknown-function': case 'unknown-member': case 'unknown-library':
          if (suggest) make(`Change to '${suggest}'`, true, (e) => e.replace(doc.uri, R(d.start, d.end), suggest));
          break;
        case 'logical-op': {
          const t = doc.getText(R(d.start, d.end));
          const word = t.includes('&&') ? 'and' : 'or';
          make(`Replace '${t}' with '${word}'`, true, (e) => e.replace(doc.uri, R(d.start, d.end), word));
          break;
        }
        case 'bang-op':
          make("Replace '!' with 'not'", true, (e) => e.replace(doc.uri, R(d.start, d.end), 'not '));
          break;
        case 'missing-import':
          if (dd.library) make(`Add import "${dd.library}";`, true, (e) => e.set(doc.uri, [importEdit(doc, an, dd.library)]));
          break;
        case 'immutable-assign':
          if (dd.declStart != null && (!dd.file || dd.file === doc.uri.fsPath) && doc.getText(R(dd.declStart, dd.declStart + 3)) === 'let') {
            make(`Change 'let' to 'var' for '${dd.name}'`, true, (e) => e.replace(doc.uri, R(dd.declStart, dd.declStart + 3), 'var'));
          }
          break;
        case 'null-immutable':
          // `let x = null` -> suggest `var x = null`.
          if (dd.declStart != null && doc.getText(R(dd.declStart, dd.declStart + 3)) === 'let') {
            make(`Change 'let' to 'var' for '${dd.name}'`, true, (e) => e.replace(doc.uri, R(dd.declStart, dd.declStart + 3), 'var'));
          }
          break;
        case 'nullable-member': {
          // `a.b` on `a: T?` -> `a?.b`
          if (dd.dotStart != null && dd.dotEnd != null) {
            make(`Replace '.' with '?.'`, true, (e) => e.replace(doc.uri, R(dd.dotStart, dd.dotEnd), '?.'));
          }
          break;
        }
        case 'nullable-call': {
          // `a.foo()` on `a: T?` -> `a?.foo()`
          if (dd.dotStart != null && dd.dotEnd != null) {
            make(`Replace '.' with '?.'`, true, (e) => e.replace(doc.uri, R(dd.dotStart, dd.dotEnd), '?.'));
          }
          break;
        }
        case 'class-no-init': {
          // Add a stub `fn init() { }` to the class body.
          if (dd.classStart != null) {
            const t = an.lineMap;
            // Find the opening `{` of the class body.
            const tokOfClass = an.parsed.tokens.find((tk) => tk.type === '{' && tk.start >= dd.classStart);
            if (tokOfClass) {
              const insertAt = tokOfClass.end;
              make(`Add 'fn init()' to '${dd.name}'`, true, (e) => e.insert(doc.uri, R(insertAt, insertAt).start, '\n\tfn init() {\n\t}\n'));
            }
          }
          break;
        }
        case 'struct-field-init':
          // `var y: Float = 0.5;` in a struct -> `var y: Float;`
          if (dd.removeFrom != null && dd.removeTo != null) {
            make(`Remove the initial value of '${dd.name}'`, true, (e) => e.delete(doc.uri, R(dd.removeFrom, dd.removeTo)));
          }
          break;
        case 'missing-field': {
          // Add a default value to the missing field on the class.
          // We can't always find the field's declaration range, so just suggest the field name as text.
          if (dd.name) {
            make(`Add '${dd.name}' field with a default`, false, (e) => {});
          }
          break;
        }
        case 'missing-semicolon': {
          let prev = null;
          for (const t of an.parsed.tokens) { if (t.end <= d.start && t.type !== 'eof') prev = t; else if (t.end > d.start) break; }
          if (prev) make("Add missing ';'", true, (e) => e.insert(doc.uri, R(prev.end, prev.end).start, ';'));
          break;
        }
        case 'type-mismatch':
          if (dd.cast) {
            const node = an.parsed.ast; void node;
            make(`Convert with 'as ${dd.cast}'`, false, (e) => e.insert(doc.uri, R(d.end, d.end).start, ` as ${dd.cast}`));
          }
          break;
        case 'import-ext': {
          const t = doc.getText(R(d.start, d.end));
          make(`Use "${dd.fixed}"`, true, (e) => e.replace(doc.uri, R(d.start, d.end), t.startsWith('"') ? `"${dd.fixed}"` : dd.fixed));
          break;
        }
        case 'unused':
          make(`Remove unused '${dd.name}'`, false, (e) => e.delete(doc.uri, R(dd.stmtStart, dd.stmtEnd)));
          break;
        case 'unused-import': case 'dup-import':
          make('Remove this import', false, (e) => {
            const p = an.lineMap.position(dd.start != null ? dd.start : d.start);
            e.delete(doc.uri, new vscode.Range(p.line, 0, p.line + 1, 0));
          });
          break;
        default: break;
      }
    }

    const wantOrganize = !context.only || context.only.contains(vscode.CodeActionKind.SourceOrganizeImports);
    if (wantOrganize) {
      const edit = organizeEdits(doc, an);
      if (edit) {
        const a = new vscode.CodeAction('Organize imports', vscode.CodeActionKind.SourceOrganizeImports);
        a.edit = new vscode.WorkspaceEdit(); a.edit.set(doc.uri, [edit]);
        out.push(a);
      }
    }
    return out;
  }
}

function register(ctx, service) {
  ctx.subscriptions.push(vscode.languages.registerCodeActionsProvider({ language: 'bytelite' }, new CodeActions(service), {
    providedCodeActionKinds: [QF, vscode.CodeActionKind.SourceOrganizeImports],
  }));
}

module.exports = { register, CodeActions, organizeEdits, importEdit };
