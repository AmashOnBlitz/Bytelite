'use strict';
/** Live checking while you type, plus real compiler diagnostics when you save. */
const vscode = require('vscode');
const compiler = require('../compiler');

const SEV = { error: vscode.DiagnosticSeverity.Error, warning: vscode.DiagnosticSeverity.Warning, hint: vscode.DiagnosticSeverity.Hint };
const TYPE_CODES = new Set(['type-mismatch', 'no-overload', 'ctor-arity', 'not-callable', 'no-operator', 'return-void', 'return-novalue', 'void-value']);

class Diagnostics {
  constructor(service, output) {
    this.service = service;
    this.output = output;
    this.live = vscode.languages.createDiagnosticCollection('bytelite');
    this.real = vscode.languages.createDiagnosticCollection('bytelite-compiler');
    this.timers = new Map();
    this.running = new Map();
  }

  // ---------------------------------------------------------------- live
  toVs(an, d) {
    const r = this.service.range(an, d.start, d.end);
    const v = new vscode.Diagnostic(r, d.message, SEV[d.severity]);
    v.source = 'bytelite'; v.code = d.code;
    if (d.tags && d.tags.includes('unnecessary')) v.tags = [vscode.DiagnosticTag.Unnecessary];
    return v;
  }

  checkNow(doc) {
    if (doc.languageId !== 'bytelite' || doc.uri.scheme !== 'file') return;
    const cfg = this.service.cfg();
    if (!cfg.get('diagnostics.live')) { this.live.delete(doc.uri); return; }
    const an = this.service.analysis(doc);
    const keep = an.diagnostics.filter((d) => {
      if (d.severity === 'hint' && !cfg.get('diagnostics.unusedHints')) return false;
      if (TYPE_CODES.has(d.code) && !cfg.get('diagnostics.typeChecks')) return false;
      return true;
    });
    this.live.set(doc.uri, keep.map((d) => this.toVs(an, d)));
  }

  schedule(doc, delay = 250) {
    const key = doc.uri.toString();
    clearTimeout(this.timers.get(key));
    this.timers.set(key, setTimeout(() => { this.timers.delete(key); this.checkNow(doc); }, delay));
  }

  recheckAll() { for (const d of vscode.workspace.textDocuments) this.checkNow(d); }

  // ---------------------------------------------------------------- compiler
  /** Run `bytelite build <file> --emit-ir` and show what it reports. Returns the compiler result. */
  async runCompiler(doc) {
    const svc = this.service, cfg = svc.cfg();
    const file = doc.uri.fsPath;
    const args = compiler.buildArgs(file, { emitIr: true, optimization: cfg.get('compiler.optimization'), extra: cfg.get('compiler.args') });
    const res = await compiler.run(svc.compilerPath(), args, { cwd: require('path').dirname(file) });
    this.publish(doc, res);
    return res;
  }

  /** Show what a compiler run reported for `doc` (also used by Build). */
  publish(doc, res) {
    const path = require('path');
    const file = doc.uri.fsPath;
    if (res.error) { this.output.appendLine(`[compiler] ${res.error}`); return []; }
    const mine = res.diagnostics.filter((d) => path.resolve(d.file) === file || path.basename(d.file) === path.basename(file));
    const live = this.live.get(doc.uri) || [];
    const out = [];
    for (const d of mine) {
      const line = Math.max(0, d.line - 1), col = Math.max(0, d.column - 1);
      // skip things the live checker already shows on the same line with the same text
      if (live.some((l) => l.range.start.line === line && l.message === d.message)) continue;
      const t = doc.lineAt(Math.min(line, doc.lineCount - 1)).text;
      const m = /^[A-Za-z_0-9]+/.exec(t.slice(col));
      const v = new vscode.Diagnostic(new vscode.Range(line, col, line, col + (m ? m[0].length : 1)), d.message, SEV[d.severity]);
      v.source = 'bytelite (compiler)'; v.code = d.stage;
      out.push(v);
    }
    this.real.set(doc.uri, out);
    return out;
  }

  async onSave(doc) {
    if (doc.languageId !== 'bytelite') return;
    this.checkNow(doc);
    if (this.service.cfg().get('diagnostics.compiler') !== 'onSave') { this.real.delete(doc.uri); return; }
    const key = doc.uri.toString();
    if (this.running.get(key)) return;
    this.running.set(key, true);
    try { await this.runCompiler(doc); } finally { this.running.delete(key); }
  }

  register(ctx) {
    const sub = ctx.subscriptions;
    sub.push(this.live, this.real);
    sub.push(vscode.workspace.onDidOpenTextDocument((d) => this.checkNow(d)));
    sub.push(vscode.workspace.onDidChangeTextDocument((e) => { this.real.delete(e.document.uri); this.schedule(e.document); }));
    sub.push(vscode.workspace.onDidSaveTextDocument((d) => this.onSave(d)));
    sub.push(vscode.workspace.onDidCloseTextDocument((d) => { this.live.delete(d.uri); this.real.delete(d.uri); }));
    sub.push(vscode.workspace.onDidChangeConfiguration((e) => { if (e.affectsConfiguration('bytelite')) this.recheckAll(); }));
    this.recheckAll();
  }
}

module.exports = { Diagnostics };
