'use strict';
/** Cross-file index: resolves imports, caches parsed modules, runs the analyzer. Pure Node. */
const path = require('path');
const fsNode = require('fs');
const { parse } = require('./parser');
const { collectDecls } = require('./symbols');
const { analyze } = require('./analyzer');
const { LIBRARY_NAMES } = require('./stdlib');

class ProjectIndex {
  /**
   * @param {object} io  { readFile(path)->string|null, exists(path)->bool, installDir()->string|null }
   */
  constructor(io) {
    this.io = Object.assign({
      readFile: (p) => { try { return fsNode.readFileSync(p, 'utf8'); } catch { return null; } },
      exists: (p) => { try { return fsNode.statSync(p).isFile(); } catch { return false; } },
      installDir: () => null,
    }, io || {});
    this.cache = new Map();     // file -> { text, parsed, decls, imports }
    this.analyses = new Map();  // file -> { text, deps, analysis }
    this.host = {
      getDecls: (f) => { const m = this.module(f); return m ? m.decls : null; },
      getImports: (f) => { const m = this.module(f); return m ? m.imports : []; },
      resolveModule: (p, from) => this.resolveModule(p, from),
      installDir: () => this.io.installDir() || '',
      moduleReaches: (from, target) => this.reaches(from, target, new Set()),
    };
  }

  invalidate(file) { if (file) { this.cache.delete(file); this.analyses.delete(file); } else { this.cache.clear(); this.analyses.clear(); } }

  resolveModule(importPath, fromFile) {
    const tryPath = (base) => {
      const full = path.resolve(base, importPath);
      return this.io.exists(full) ? full : null;
    };
    const local = tryPath(path.dirname(fromFile));
    if (local) return local;
    const inst = this.io.installDir();
    return inst ? tryPath(inst) : null;
  }

  module(file, textOverride) {
    const text = textOverride !== undefined ? textOverride : this.io.readFile(file);
    if (text === null || text === undefined) return null;
    const c = this.cache.get(file);
    if (c && c.text === text) return c;
    const parsed = parse(text);
    const decls = collectDecls(parsed, file);
    const imports = [];
    for (const node of decls.imports) {
      const p = node.path;
      const info = { node, path: p, kind: 'unknown', resolved: null, lib: null };
      if (LIBRARY_NAMES.includes(p)) { info.kind = 'library'; info.lib = p; }
      else if (path.extname(p) === '.byt') {
        const r = this.resolveModule(p, file);
        if (r) { info.kind = 'module'; info.resolved = r; } else info.kind = 'missing';
      } else info.kind = 'badext';
      imports.push(info);
    }
    const m = { text, parsed, decls, imports };
    this.cache.set(file, m);
    return m;
  }

  reaches(from, target, seen) {
    if (seen.has(from)) return false;
    seen.add(from);
    const m = this.module(from);
    if (!m) return false;
    for (const imp of m.imports) {
      if (imp.kind !== 'module') continue;
      if (imp.resolved === target || this.reaches(imp.resolved, target, seen)) return true;
    }
    return false;
  }

  /** Files transitively imported by `file` (excluding itself). */
  dependencies(file) {
    const out = new Set();
    const walk = (f) => {
      const m = this.module(f);
      if (!m) return;
      for (const imp of m.imports) if (imp.kind === 'module' && !out.has(imp.resolved) && imp.resolved !== file) { out.add(imp.resolved); walk(imp.resolved); }
    };
    walk(file);
    return out;
  }

  analyze(file, text) {
    const c = this.analyses.get(file);
    // re-analyze if the text OR any imported module's text changed
    const depTexts = (deps) => deps.map((d) => { const m = this.module(d); return m ? m.text : null; });
    if (c && c.text === text) {
      const now = depTexts(c.deps);
      if (now.length === c.depTexts.length && now.every((t, i) => t === c.depTexts[i])) return c.analysis;
    }
    this.cache.delete(file);
    this.module(file, text);
    const analysis = analyze(file, text, this.host);
    const deps = [...this.dependencies(file)];
    this.analyses.set(file, { text, deps, depTexts: depTexts(deps), analysis });
    return analysis;
  }
}

module.exports = { ProjectIndex };
