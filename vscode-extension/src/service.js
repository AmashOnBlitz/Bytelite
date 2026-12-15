'use strict';
/**
 * The language service: the one place every feature asks "what does this file mean?".
 * It reads open editors first (so unsaved text counts), falls back to disk, and keeps a list of every
 * .byt file in the workspace for rename / references / workspace symbols.
 */
const vscode = require('vscode');
const fs = require('fs');
const path = require('path');
const { ProjectIndex } = require('./core/project');

class LanguageService {
  constructor() {
    this.openDocs = () => vscode.workspace.textDocuments;
    this.index = new ProjectIndex({
      readFile: (p) => this.readFile(p),
      exists: (p) => this.fileExists(p),
      installDir: () => this.installDir() || null,
    });
    this.files = new Set();          // every .byt file we know about in the workspace
    this.scanned = false;
    this.listeners = new Set();      // called when the file list changes
  }

  // ---------------------------------------------------------------- settings
  cfg() { return vscode.workspace.getConfiguration('Bytevite'); }

  compilerPath() { return this.cfg().get('compiler.path') || 'Bytevite'; }

  /** Where `import "x.byt"` looks after the file's own folder. */
  installDir() {
    const set = this.cfg().get('compiler.installDir');
    if (set) return set;
    const cp = this.compilerPath();
    if (path.isAbsolute(cp)) {
      const guess = path.resolve(path.dirname(cp), '..', 'share', 'Bytevite');
      try { if (fs.statSync(guess).isDirectory()) return guess; } catch { /* not there */ }
    }
    return '';
  }

  // ---------------------------------------------------------------- file access
  openDoc(file) { return this.openDocs().find((d) => d.uri.scheme === 'file' && d.uri.fsPath === file); }

  readFile(file) {
    const open = this.openDoc(file);
    if (open) return open.getText();
    try { return fs.readFileSync(file, 'utf8'); } catch { return null; }
  }

  fileExists(file) {
    if (this.openDoc(file)) return true;
    try { return fs.statSync(file).isFile(); } catch { return false; }
  }

  // ---------------------------------------------------------------- analysis
  analysis(doc) { return this.index.analyze(doc.uri.fsPath, doc.getText()); }

  analysisFor(file) {
    const text = this.readFile(file);
    return text === null ? null : this.index.analyze(file, text);
  }

  invalidate(file) { this.index.invalidate(file); }

  // ---------------------------------------------------------------- workspace index
  async scan() {
    const found = await vscode.workspace.findFiles('**/*.byt', '**/{node_modules,out,build,.git}/**');
    this.files = new Set(found.map((u) => u.fsPath));
    for (const d of this.openDocs()) if (d.languageId === 'Bytevite' && d.uri.scheme === 'file') this.files.add(d.uri.fsPath);
    this.scanned = true;
    this.fire();
  }

  watch(ctx) {
    const w = vscode.workspace.createFileSystemWatcher('**/*.byt');
    const touch = (u) => { this.index.invalidate(u.fsPath); };
    w.onDidCreate((u) => { this.files.add(u.fsPath); touch(u); this.fire(); });
    w.onDidDelete((u) => { this.files.delete(u.fsPath); touch(u); this.fire(); });
    w.onDidChange(touch);
    ctx.subscriptions.push(w);
  }

  onFilesChanged(fn) { this.listeners.add(fn); return { dispose: () => this.listeners.delete(fn) }; }
  fire() { for (const fn of this.listeners) { try { fn(); } catch { /* a view failing must not break others */ } } }

  workspaceFiles() {
    const all = new Set(this.files);
    for (const d of this.openDocs()) if (d.languageId === 'Bytevite' && d.uri.scheme === 'file') all.add(d.uri.fsPath);
    return [...all].sort();
  }

  // ---------------------------------------------------------------- symbols at a place
  /** Every place a top-level thing, field or method is *declared* (the analyzer only logs locals as refs). */
  declSites(an) {
    const out = [];
    for (const sym of an.decls.order) {
      out.push({ sym, start: sym.nameStart, end: sym.nameEnd });
      if (sym.kind === 'class' || sym.kind === 'struct') {
        for (const f of sym.fields) out.push({ sym: f, start: f.nameStart, end: f.nameEnd });
        for (const list of sym.methods.values()) for (const m of list) out.push({ sym: m, start: m.nameStart, end: m.nameEnd });
        for (const m of sym.inits) out.push({ sym: m, start: m.nameStart, end: m.nameEnd });
      }
    }
    return out;
  }

  /** The symbol under `offset`: { sym, start, end, access, cands } or null. */
  symbolAt(an, offset) {
    // zero-width refs (the implicit `self` parameter) are skipped; the narrowest real ref wins
    let r = null;
    for (const x of an.refs) if (x.sym && x.end > x.start && x.start <= offset && offset <= x.end && (!r || x.end - x.start < r.end - r.start)) r = x;
    if (r) return { sym: r.sym, start: r.start, end: r.end, access: r.access, cands: r.cands };
    for (const d of this.declSites(an)) if (d.start <= offset && offset <= d.end) return { sym: d.sym, start: d.start, end: d.end, access: 'decl' };
    return null;
  }

  /** All uses of `sym` in one analysis: [{ start, end, access }], including its declaration. */
  usesIn(an, sym) {
    const out = [];
    const same = (s) => s && s.key === sym.key && (s.library || sym.library || s.file === sym.file);
    for (const r of an.refs) if (same(r.sym) && r.access !== 'ns') out.push({ start: r.start, end: r.end, access: r.access });
    for (const d of this.declSites(an)) if (same(d.sym) && !out.some((o) => o.start === d.start)) out.push({ start: d.start, end: d.end, access: 'decl' });
    return out.sort((a, b) => a.start - b.start);
  }

  /** Uses of `sym` across the workspace: Map(file -> uses[]). Locals only need their own file. */
  usesEverywhere(sym, fromFile) {
    const result = new Map();
    const files = sym.isLocal ? [fromFile] : this.workspaceFiles();
    for (const f of files) {
      const an = this.analysisFor(f);
      if (!an) continue;
      const u = this.usesIn(an, sym);
      if (u.length) result.set(f, { an, uses: u });
    }
    return result;
  }

  // ---------------------------------------------------------------- vscode helpers
  range(an, start, end) {
    const a = an.lineMap.position(start), b = an.lineMap.position(end);
    return new vscode.Range(a.line, a.character, b.line, b.character);
  }
  location(an, file, start, end) { return new vscode.Location(vscode.Uri.file(file), this.range(an, start, end)); }
}

module.exports = { LanguageService };
