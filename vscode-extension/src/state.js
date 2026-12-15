'use strict';
/** Remembers the last ByteVite editor, so menu clicks still know which file you meant while a panel has focus. */
const vscode = require('vscode');
const state = { doc: null, panelColumn: null, lastBuild: null, buildEvent: new vscode.EventEmitter() };

function track(ctx) {
  const pick = (ed) => { if (ed && ed.document.languageId === 'bytevite' && ed.document.uri.scheme === 'file') state.doc = ed.document; };
  pick(vscode.window.activeTextEditor);
  ctx.subscriptions.push(vscode.window.onDidChangeActiveTextEditor(pick));
}

/** The file a command should act on: explicit uri > active editor > last ByteVite editor. */
function targetDoc(arg) {
  if (arg && arg.fsPath) {
    const open = vscode.workspace.textDocuments.find((d) => d.uri.fsPath === arg.fsPath);
    if (open) return open;
  }
  const ed = vscode.window.activeTextEditor;
  if (ed && ed.document.languageId === 'bytevite') return ed.document;
  return state.doc && !state.doc.isClosed ? state.doc : null;
}

/** Short, display-ready summaries for the menu / Home status rows. */
function summaries(doc) {
  let diag = '', diagState = '';
  if (doc) {
    const all = vscode.languages.getDiagnostics(doc.uri);
    const e = all.filter((d) => d.severity === vscode.DiagnosticSeverity.Error).length;
    const w = all.filter((d) => d.severity === vscode.DiagnosticSeverity.Warning).length;
    diag = e || w ? `${e} error${e === 1 ? '' : 's'}, ${w} warning${w === 1 ? '' : 's'}` : 'no problems';
    diagState = e ? 'bad' : w ? 'warn' : 'ok';
  }
  const b = state.lastBuild;
  const build = !b ? null : b.upToDate ? { state: 'ok', text: `${b.file} up to date` }
    : { state: b.ok ? 'ok' : 'bad', text: `${b.file} ${b.ok ? 'built' : 'failed'} in ${(b.ms / 1000).toFixed(1)}s` };
  return { diag, diagState, build };
}

module.exports = { state, track, targetDoc, summaries };
