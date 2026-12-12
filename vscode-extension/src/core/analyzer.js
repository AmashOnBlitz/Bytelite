'use strict';
/**
 * ByteLite analyzer: scopes, name resolution, light type inference, flow analysis, diagnostics.
 * It mirrors src/semantic/SemanticAnalyzer.cpp wording. Rule of thumb: when a type is unknown we stay
 * silent — a missed warning is better than a false red squiggle on valid code.
 */
const path = require('path');
const { parse } = require('./parser');
const S = require('./symbols');
const { LIBRARIES, LIBRARY_NAMES, ARRAY_METHODS, PRIMITIVES } = require('./stdlib');

const { isArrayType, elemType, isNumeric, didYouMean, closest, collectDecls, librarySymbols, signatureOf } = S;

const ERR = 'error', WARN = 'warning', HINT = 'hint';

class Scope {
  constructor(parent, start, end, kind) {
    this.parent = parent; this.start = start; this.end = end; this.kind = kind; this.vars = new Map();
  }
  lookup(name) {
    for (let s = this; s; s = s.parent) { const v = s.vars.get(name); if (v) return v; }
    return null;
  }
}

class Analysis {
  constructor(file, text, parsed) {
    this.file = file; this.text = text; this.parsed = parsed; this.lineMap = parsed.lineMap;
    this.diagnostics = [];
    this.refs = [];          // { start, end, sym, access }
    this.scopes = [];        // all scopes (for completion)
    this.symbols = [];       // all declared symbols (for outline / references)
    this.imports = [];       // resolved imports
    this.calls = [];         // resolved call sites { node, cands, sym }
    this.decls = null;
    this.env = null;
    this.moduleErrors = false;
  }
  scopeAt(offset) {
    let best = null;
    for (const s of this.scopes) {
      if (s.start <= offset && offset <= s.end && (!best || (s.end - s.start) <= (best.end - best.start))) best = s;
    }
    return best;
  }
  refAt(offset) {
    let best = null;
    for (const r of this.refs) if (r.start <= offset && offset <= r.end && (!best || r.end - r.start < best.end - best.start)) best = r;
    return best;
  }
  /** Variables visible at offset (declared before it). */
  visibleLocals(offset) {
    const out = new Map();
    for (let s = this.scopeAt(offset); s; s = s.parent) {
      for (const [n, v] of s.vars) if (!out.has(n) && (v.declEnd === undefined || v.declEnd <= offset)) out.set(n, v);
    }
    return out;
  }
  enclosingFunction(offset) {
    for (const s of this.scopes) if (s.kind === 'function' && s.start <= offset && offset <= s.end) return s.fn;
    return null;
  }
}

/** Builds the set of names visible in `own` given resolved imports. */
function buildEnv(own, importInfos, host) {
  const env = {
    functions: new Map(), types: new Map(), globals: new Map(), libs: new Set(['prelude']),
    namespaces: new Map(), constants: new Map(), modules: [],
  };
  const addFn = (f) => { if (!env.functions.has(f.name)) env.functions.set(f.name, []); env.functions.get(f.name).push(f); };
  const addOwn = (d) => {
    for (const list of d.functions.values()) for (const f of list) {
      const dup = (env.functions.get(f.name) || []).find((o) => !o.builtin && S.sigKey(o) === S.sigKey(f) && o.file === f.file);
      if (!dup) addFn(f);
    }
    for (const [n, t] of d.types) if (!env.types.has(n)) env.types.set(n, t);
    for (const [n, g] of d.globals) if (!env.globals.has(n)) env.globals.set(n, g);
  };
  addOwn(own);
  const seen = new Set([own.file]);
  const addLib = (name) => {
    if (env.libs.has(name) && name !== 'prelude' && env.namespaces.has(name)) return;
    env.libs.add(name);
    const ls = librarySymbols(name);
    for (const list of ls.functions.values()) for (const f of list) addFn(f);
    for (const [n, c] of ls.constants) env.constants.set(n, c);
    for (const [n, t] of ls.classes) if (!env.types.has(n)) env.types.set(n, t);
    env.namespaces.set(name, { kind: 'library', name, lib: ls });
  };
  addLib('prelude');
  const visit = (infos) => {
    for (const imp of infos) {
      if (imp.kind === 'library') addLib(imp.lib);
      else if (imp.kind === 'module' && imp.resolved && !seen.has(imp.resolved)) {
        seen.add(imp.resolved);
        const mod = host.getDecls(imp.resolved);
        if (!mod) continue;
        env.modules.push(mod);
        env.namespaces.set(path.basename(imp.resolved, '.byt'), { kind: 'module', name: path.basename(imp.resolved, '.byt'), decls: mod, file: imp.resolved });
        addOwn(mod);
        visit(host.getImports(imp.resolved));
      }
    }
  };
  visit(importInfos);
  return env;
}

/** Resolve the import statements of `parsed` (diagnostics are emitted by the analyzer). */
function resolveImports(decls, file, host) {
  const out = [];
  for (const node of decls.imports) {
    const p = node.path;
    const info = { node, path: p, kind: 'unknown', resolved: null, lib: null };
    if (LIBRARY_NAMES.includes(p)) { info.kind = 'library'; info.lib = p; }
    else if (path.extname(p) === '.byt') {
      const r = host.resolveModule(p, file);
      if (r) { info.kind = 'module'; info.resolved = r; } else info.kind = 'missing';
    } else info.kind = 'badext';
    out.push(info);
  }
  return out;
}

// -------------------------------------------------------------------------------------------------
class Analyzer {
  constructor(file, text, host) {
    this.file = file; this.host = host;
    const parsed = parse(text);
    this.an = new Analysis(file, text, parsed);
    this.parsed = parsed;
    this.fn = null; this.owner = null; this.loopDepth = 0; this.scope = null;
    this.da = { set: new Set(), dead: false };
    this.nextId = 1;
  }

  diag(start, end, severity, message, code, data, tags) {
    this.an.diagnostics.push({ start, end: Math.max(end, start + 1), severity, message, code, data, tags });
  }
  err(start, end, message, code, data) { this.diag(start, end, ERR, message, code, data); }

  run() {
    const an = this.an, parsed = this.parsed;
    // lexer / parser errors first
    for (const e of parsed.lexErrors) {
      let code = 'lex';
      if (/&&|\|\|/.test(e.message)) code = 'logical-op';
      else if (/unexpected '!'/.test(e.message)) code = 'bang-op';
      this.err(e.start, e.end, e.message, code);
    }
    for (const e of parsed.parseErrors) {
      let code = 'parse';
      if (/expected ';'/.test(e.message)) code = 'missing-semicolon';
      else if (/declaration is not allowed here/.test(e.message)) code = 'decl-needs-braces';
      this.err(e.start, e.end, e.message, code);
    }

    const decls = collectDecls(parsed, this.file);
    an.decls = decls;
    an.imports = resolveImports(decls, this.file, this.host);
    an.env = buildEnv(decls, an.imports, this.host);
    this.env = an.env;
    this.checkImports();
    this.declareSymbols();
    this.walkProgram();
    this.reportUnused();
    an.diagnostics.sort((a, b) => a.start - b.start);
    return an;
  }

  // ---- imports ----
  checkImports() {
    const seen = new Map();
    for (const imp of this.an.imports) {
      const n = imp.node;
      const range = [n.pathStart, n.pathEnd];
      if (seen.has(imp.path)) this.diag(range[0], range[1], WARN, `'${imp.path}' is already imported`, 'dup-import');
      seen.set(imp.path, true);
      if (imp.kind === 'badext') {
        const sugg = closest(imp.path, LIBRARY_NAMES);
        if (sugg) this.err(range[0], range[1], `unknown library '${imp.path}'; did you mean '${sugg}'?`, 'unknown-library', { suggest: sugg });
        else this.err(range[0], range[1], `user modules must use .byt extension: import "${imp.path}.byt"; (std libs like math use bare name)`, 'import-ext', { fixed: imp.path + '.byt' });
      } else if (imp.kind === 'missing') {
        this.err(range[0], range[1], `cannot find module '${imp.path}'; no such file next to ${path.basename(this.file)}${this.host.installDir() ? ' or in ' + this.host.installDir() : ''}`, 'missing-module', { path: imp.path });
        this.an.moduleErrors = true;
      }
    }
  }

  // ---- declaration-level checks ----
  declareSymbols() {
    const { an } = this, d = an.decls;
    const seenFn = new Map();
    for (const sym of d.order) {
      if (sym.kind === 'function') {
        an.symbols.push(sym);
        this.checkFunctionDecl(sym);
        const k = sym.name + '(' + S.sigKey(sym) + ')';
        if (seenFn.has(k)) {
          this.err(sym.nameStart, sym.nameEnd, `'${signatureOf(sym)}' is already defined (first defined on line ${an.lineMap.position(seenFn.get(k).nameStart).line + 1})`, 'redefinition');
        } else seenFn.set(k, sym);
        if (d.types.has(sym.name)) this.err(sym.nameStart, sym.nameEnd, `'${sym.name}' is already the name of a type`, 'dup');
      } else if (sym.kind === 'class' || sym.kind === 'struct') {
        an.symbols.push(sym);
        this.checkTypeDecl(sym);
      } else if (sym.kind === 'variable') {
        an.symbols.push(sym);
      }
    }
    // duplicate type names
    const seenType = new Map();
    for (const sym of d.order) {
      if (sym.kind !== 'class' && sym.kind !== 'struct') continue;
      if (PRIMITIVES.includes(sym.name) || sym.name === 'Void') this.err(sym.nameStart, sym.nameEnd, `'${sym.name}' is already a type name`, 'dup');
      else if (seenType.has(sym.name)) this.err(sym.nameStart, sym.nameEnd, `'${sym.name}' is already a type name`, 'dup');
      seenType.set(sym.name, sym);
    }
    // main()
    const mains = (d.functions.get('main') || []);
    mains.forEach((m, i) => {
      if (i > 0) this.err(m.nameStart, m.nameEnd, `main cannot be overloaded (the first main is on line ${an.lineMap.position(mains[0].nameStart).line + 1})`, 'main-overload');
      if (m.params.length) this.err(m.nameStart, m.nameEnd, 'main takes no parameters', 'main-params');
      if (m.node.returnType && this.knownType(m.ret) && m.ret !== 'Void' && m.ret !== 'Int') this.err(m.node.returnType.start, m.node.returnType.end, 'main must return Void or Int', 'main-return');
    });
    // shadowing a library function
    for (const f of d.order) {
      if (f.kind !== 'function' || f.isOperator) continue;
      for (const lf of this.env.functions.get(f.name) || []) {
        if (lf.builtin && S.sigKey(lf) === S.sigKey(f)) {
          this.diag(f.nameStart, f.nameEnd, WARN,
            `User-defined function ${signatureOf(f)} shadows a native function from ${lf.library}. Consider using ${lf.library}.${f.name}() when you intend to call the native implementation.`, 'shadow');
          break;
        }
      }
    }
  }

  knownType(name) {
    if (!name) return true;
    const base = name.replace(/\[\]/g, '');
    return PRIMITIVES.includes(base) || base === 'Void' || this.env.types.has(base);
  }

  checkTypeRef(ref, { allowVoid = false } = {}) {
    if (!ref) return;
    const base = ref.base;
    if (base === 'Void') {
      if (ref.dims > 0) this.err(ref.start, ref.end, 'arrays of Void are not allowed', 'void-array');
      return;
    }
    if (PRIMITIVES.includes(base)) return;
    const t = this.env.types.get(base);
    if (t) {
      this.an.refs.push({ start: ref.start, end: ref.baseEnd, sym: t, access: 'type' });
      return;
    }
    let msg = `unknown type '${base}'`;
    let data;
    const cap = base[0].toUpperCase() + base.slice(1);
    if (cap !== base && (PRIMITIVES.includes(cap) || cap === 'Void' || this.env.types.has(cap))) { msg += `; did you mean '${cap}'?`; data = { suggest: cap }; }
    else {
      const c = closest(base, [...PRIMITIVES, 'Void', ...this.env.types.keys()]);
      if (c) { msg += `; did you mean '${c}'?`; data = { suggest: c }; }
    }
    this.err(ref.start, ref.baseEnd, msg, 'unknown-type', data);
  }

  checkFunctionDecl(sym) {
    const node = sym.node;
    for (const p of node.params) this.checkTypeRef(p.type);
    if (node.returnType) this.checkTypeRef(node.returnType, { allowVoid: true });
    if (sym.isOperator) this.checkOperator(sym);
    const seen = new Set();
    for (const p of node.params) {
      if (seen.has(p.name)) this.err(p.nameStart, p.nameEnd, `parameter '${p.name}' is declared twice`, 'dup');
      seen.add(p.name);
    }
  }

  checkOperator(sym) {
    const op = sym.name.slice('operator'.length);
    const userTypes = sym.params.some((p) => p.type && this.env.types.has(p.type.replace(/\[\]/g, '')) && !isArrayType(p.type));
    if (!userTypes && sym.params.length) {
      this.err(sym.nameStart, sym.nameEnd, `at least one parameter of operator${op} must be a struct or class (Int + Int can't be redefined)`, 'operator');
    }
    if (['==', '<', '<=', '>', '>='].includes(op) && this.knownType(sym.ret) && sym.ret !== 'Bool') this.err(sym.node.returnType ? sym.node.returnType.start : sym.nameStart, sym.node.returnType ? sym.node.returnType.end : sym.nameEnd, `operator${op} must return Bool`, 'operator');
    const n = sym.params.length;
    const ok = op === '-' ? (n === 1 || n === 2) : n === 2;
    if (!ok) this.err(sym.nameStart, sym.nameEnd, `operator${op} takes ${op === '-' ? '1 or 2' : '2'} parameters, but this has ${n}`, 'operator');
  }

  checkTypeDecl(t) {
    const node = t.node;
    const seen = new Map();
    for (const f of t.fields) {
      this.checkTypeRef(f.node.type);
      if (seen.has(f.name)) this.err(f.nameStart, f.nameEnd, `'${t.name}' already has a field called '${f.name}'`, 'dup');
      seen.set(f.name, f);
      this.an.symbols.push(f);
    }
    const seenM = new Set();
    for (const m of [...t.inits, ...[...t.methods.values()].flat()]) {
      this.checkFunctionDecl(m);
      if (m.name === 'init' && m.node.returnType && this.knownType(m.ret) && m.ret !== 'Void') this.err(m.node.returnType.start, m.node.returnType.end, 'fn init must return Void; a constructor builds the object, it does not return a value', 'init-return');
      const k = m.name + '(' + S.sigKey(m) + ')';
      if (seenM.has(k)) this.err(m.nameStart, m.nameEnd, `'${signatureOf(m)}' is already defined`, 'redefinition');
      seenM.add(k);
      if (seen.has(m.name)) this.err(m.nameStart, m.nameEnd, `'${t.name}' already has a field called '${m.name}'`, 'dup');
      this.an.symbols.push(m);
    }
  }

  // ---- walking ----
  push(start, end, kind, extra) {
    const s = new Scope(this.scope, start, end, kind);
    if (extra) Object.assign(s, extra);
    this.scope = s; this.an.scopes.push(s);
    return s;
  }
  pop() { this.scope = this.scope.parent; }

  declareLocal(kind, name, nameStart, nameEnd, type, mutable, node, declEnd) {
    const sym = {
      kind, name, type, mutable, nameStart, nameEnd, file: this.file, node, declEnd, reads: 0, writes: 0,
      key: `local:${this.file}:${nameStart}`, isLocal: true,
    };
    const prev = this.scope.vars.get(name);
    if (prev && kind !== 'parameter') {
      this.err(nameStart, nameEnd, `'${name}' is already declared in this scope (line ${this.an.lineMap.position(prev.nameStart).line + 1})`, 'redeclared');
    } else this.scope.vars.set(name, sym);
    if (prev && kind !== 'parameter') this.scope.vars.set(name, sym);
    this.an.symbols.push(sym);
    this.an.refs.push({ start: nameStart, end: nameEnd, sym, access: 'decl' });
    return sym;
  }

  walkProgram() {
    const an = this.an;
    this.push(0, this.parsed.text.length, 'global');
    for (const node of this.parsed.ast.body) {
      if (node.kind === 'Function') this.walkFunction(node, null);
      else if (node.kind === 'TypeDecl') this.walkTypeDecl(node);
      else if (node.kind === 'VarDecl') this.walkGlobal(node);
    }
    // refs for declaration names of top-level things
    for (const sym of an.decls.order) an.refs.push({ start: sym.nameStart, end: sym.nameEnd, sym, access: 'decl' });
    this.pop();
  }

  walkGlobal(node) {
    if (node.incomplete) return;
    const sym = this.env.globals.get(node.name);
    this.checkTypeRef(node.type);
    if (!node.init) { this.err(node.nameStart, node.nameEnd, `global '${node.name}' needs an initializer`, 'global-init'); return; }
    this.fn = null;
    const declared = node.type ? node.type.name : null;
    const t = this.expr(node.init, declared);
    if (sym && sym.file === this.file) {
      if (!sym.type) sym.type = t && t !== 'Void' ? t : null;
      sym.inferred = !node.type;
    }
    this.checkInit(node, declared, t);
  }

  walkTypeDecl(node) {
    const t = this.env.types.get(node.name);
    for (const f of node.fields) {
      if (f.init) {
        const declared = f.type ? f.type.name : null;
        this.owner = null; this.fn = null;
        const it = this.expr(f.init, declared);
        if (declared && it && it !== 'Void' && this.knownType(declared) && !this.coercible(it, declared)) {
          this.err(f.init.start, f.init.end, `field '${f.name}' of '${node.name}' is ${declared}, but its default value is ${it}${this.hint(it, declared)}`, 'type-mismatch');
        }
      }
    }
    for (const m of node.methods) this.walkFunction(m, t && t.file === this.file ? t : null);
  }

  walkFunction(node, ownerType) {
    if (node.isNative || !node.body) { return; }
    const sym = ownerType
      ? ((node.name === 'init' ? ownerType.inits : (ownerType.methods.get(node.name) || [])).find((m) => m.node === node))
      : (this.an.decls.functions.get(node.name) || []).find((f) => f.node === node);
    this.fn = { sym, node, ret: node.name === 'init' ? 'Void' : (node.returnType ? node.returnType.name : 'Void'), isInit: node.name === 'init' };
    this.owner = ownerType;
    this.loopDepth = 0;
    this.da = { set: new Set(), dead: false };
    const fscope = this.push(node.start, node.body.end, 'function', { fn: sym });
    if (ownerType) {
      const selfSym = this.declareLocal('parameter', 'self', node.nameStart, node.nameStart, ownerType.name, false, node, 0);
      selfSym.isSelf = true; selfSym.declEnd = 0;
      this.an.refs.pop(); // self has no decl range
      this.an.symbols.pop();
    }
    for (const p of node.params) {
      const ps = this.declareLocal('parameter', p.name, p.nameStart, p.nameEnd, p.type ? p.type.name : null, true, p, 0);
      ps.declEnd = 0; ps.fnSym = sym;
    }
    this.block(node.body, false);
    this.pop();
    const retType = this.fn.ret;
    if (retType !== 'Void' && this.knownType(retType) && !node.isNative && !this.alwaysReturns(node.body) && !node.body.incomplete) {
      this.diag(node.nameStart, node.nameEnd, WARN, `control reaches end of non-Void function '${node.name}'; a default value was inserted`, 'fall-off');
    }
    this.fn = null; this.owner = null;
  }

  // ---- flow helpers ----
  alwaysReturns(s) {
    if (!s) return false;
    switch (s.kind) {
      case 'Return': return true;
      case 'Block': return s.body.some((x) => this.alwaysReturns(x));
      case 'If': return !!s.else && this.alwaysReturns(s.then) && this.alwaysReturns(s.else);
      case 'While': return this.isTrueLit(s.cond) && !this.hasBreak(s.body);
      case 'For': return this.isTrueLit(s.cond) && !this.hasBreak(s.body);
      default: return false;
    }
  }
  isTrueLit(e) { return e && (e.kind === 'Bool' && e.value === true || (e.kind === 'Paren' && this.isTrueLit(e.expr))); }
  hasBreak(s) {
    if (!s) return false;
    switch (s.kind) {
      case 'Break': return true;
      case 'Block': return s.body.some((x) => this.hasBreak(x));
      case 'If': return this.hasBreak(s.then) || this.hasBreak(s.else);
      default: return false; // nested loops own their breaks
    }
  }

  cloneDA() { return { set: new Set(this.da.set), dead: this.da.dead }; }
  mergeDA(a, b) {
    if (a.dead) return b;
    if (b.dead) return a;
    return { set: new Set([...a.set].filter((x) => b.set.has(x))), dead: false };
  }

  // ---- statements ----
  block(node, newScope = true) {
    if (newScope) this.push(node.start, node.end, 'block');
    for (const s of node.body) this.stmt(s);
    if (newScope) this.pop();
  }

  stmt(s) {
    switch (s.kind) {
      case 'Block': this.block(s); break;
      case 'VarDecl': this.varDecl(s); break;
      case 'If': {
        this.cond(s.cond, 'if');
        const before = this.cloneDA();
        this.scopedBody(s.then);
        const afterThen = this.da;
        this.da = before;
        if (s.else) this.scopedBody(s.else);
        this.da = this.mergeDA(afterThen, this.da);
        break;
      }
      case 'While': {
        this.cond(s.cond, 'while');
        const before = this.cloneDA();
        this.loopDepth++; this.scopedBody(s.body); this.loopDepth--;
        this.da = before;
        break;
      }
      case 'For': {
        this.push(s.start, s.end, 'block');
        this.stmt(s.init);
        this.cond(s.cond, 'for');
        const before = this.cloneDA();
        this.loopDepth++;
        this.scopedBody(s.body);
        this.stmt(s.step);
        this.loopDepth--;
        this.da = before;
        this.pop();
        break;
      }
      case 'ForRange': {
        this.push(s.start, s.end, 'block');
        const a = this.expr(s.from), b = this.expr(s.to);
        if (a && a !== 'Int') this.err(s.from.start, s.from.end, `the start of a range must be Int, but this is ${a}${this.hint(a, 'Int')}`, 'type-mismatch');
        if (b && b !== 'Int') this.err(s.to.start, s.to.end, `the end of a range must be Int, but this is ${b}${this.hint(b, 'Int')}`, 'type-mismatch');
        this.declareLocal('variable', s.name, s.nameStart, s.nameEnd, 'Int', true, s, s.nameEnd).isLoopVar = true;
        const before = this.cloneDA();
        this.loopDepth++; this.scopedBody(s.body); this.loopDepth--;
        this.da = before;
        this.pop();
        break;
      }
      case 'Return': this.returnStmt(s); break;
      case 'Break': if (!this.loopDepth) this.err(s.start, s.end, "'break' is only allowed inside a loop", 'break-outside'); this.da = { set: this.da.set, dead: true }; break;
      case 'Continue': if (!this.loopDepth) this.err(s.start, s.end, "'continue' is only allowed inside a loop", 'break-outside'); this.da = { set: this.da.set, dead: true }; break;
      case 'Assign': this.assign(s); break;
      case 'ExprStmt': this.expr(s.expr); break;
      default: break;
    }
  }

  scopedBody(s) {
    if (s.kind === 'Block') this.block(s);
    else this.stmt(s);
  }

  cond(e, what) {
    const t = this.expr(e);
    if (t && t !== 'Bool') {
      this.err(e.start, e.end, `${what === 'if' ? "an 'if'" : `a '${what}'`} condition must be Bool, but this is ${t}`, 'type-mismatch');
    }
  }

  varDecl(s) {
    if (s.incomplete && !s.name) return;
    this.checkTypeRef(s.type);
    const declared = s.type ? s.type.name : null;
    let t = null;
    if (s.init) t = this.expr(s.init, declared);
    this.checkInit(s, declared, t);
    if (s.init && !declared && s.init.kind === 'Array' && s.init.elements.length === 0) {
      this.err(s.init.start, s.init.end, `cannot infer the element type of []; write the type: var ${s.name}: Int[] = [];`, 'infer-array');
    }
    let type = declared && this.knownType(declared) ? declared : (declared ? null : (t && t !== 'Void' ? t : null));
    if (declared && !this.knownType(declared)) type = null;
    const sym = this.declareLocal('variable', s.name, s.nameStart, s.nameEnd, type, s.isVar, s, s.end);
    sym.inferred = !declared; sym.hasInit = !!s.init;
    if (!s.init && s.isVar) { sym.needsAssign = true; this.da.set.delete(sym); }
    if (s.init) this.da.set.add(sym);
  }

  checkInit(s, declared, t) {
    if (!s.init) return;
    if (t === 'Void') { this.err(s.init.start, s.init.end, `cannot initialize '${s.name}' with a Void value`, 'void-value'); return; }
    if (declared && t && this.knownType(declared) && !this.coercible(t, declared)) {
      this.err(s.init.start, s.init.end, `cannot initialize '${s.name}' (${declared}) with a value of type ${t}${this.hint(t, declared)}`, 'type-mismatch', this.castFix(t, declared));
    }
  }

  castFix(from, to) {
    if (from === 'Float' && to === 'Int') return { cast: 'Int' };
    if (from === 'Int' && to === 'Float') return undefined;
    return undefined;
  }

  returnStmt(s) {
    const fn = this.fn;
    if (!fn) { this.err(s.start, s.end, "'return' is only allowed inside a function", 'return-outside'); return; }
    if (fn.ret === 'Void') {
      if (s.value) {
        const t = this.expr(s.value);
        if (t !== null || true) this.err(s.value.start, s.value.end, "this function returns Void, but you wrote 'return <value>'", 'return-void');
      }
    } else if (!s.value) {
      this.err(s.start, s.end, `this function returns ${fn.ret}, but you wrote 'return' with no value`, 'return-novalue');
    } else {
      const t = this.expr(s.value, fn.ret);
      if (t === 'Void') this.err(s.value.start, s.value.end, "a Void value can't be returned", 'void-value');
      else if (t && this.knownType(fn.ret) && !this.coercible(t, fn.ret)) {
        this.err(s.value.start, s.value.end, `cannot return a ${t} from a function that returns ${fn.ret}${this.hint(t, fn.ret)}`, 'type-mismatch', this.castFix(t, fn.ret));
      }
    }
    this.da = { set: this.da.set, dead: true };
  }

  assign(s) {
    const tgt = s.target;
    let targetType = null;
    let targetSym = null;
    if (tgt.kind === 'Ident') {
      targetSym = this.lookupVar(tgt.name);
      targetType = this.expr(tgt, null, 'write');
      if (targetSym && targetSym.mutable === false && !targetSym.builtin) {
        const what = targetSym.kind === 'variable' ? "it was declared with 'let'" : null;
        if (what) {
          const msg = s.op === '=' ? "cannot assign to an immutable value; it was declared with 'let'" : `cannot assign to an immutable value with '${s.op}'`;
          this.err(tgt.start, tgt.end, msg, 'immutable-assign', { name: tgt.name, declStart: targetSym.node ? targetSym.node.start : null, file: targetSym.file });
        }
      }
    } else {
      targetType = this.expr(tgt, null, 'write');
      if (tgt.kind === 'Member' && tgt.$sym && tgt.$sym.kind === 'field' && tgt.$sym.isVar === false && !(this.fn && this.fn.isInit && this.owner && this.owner.name === tgt.$sym.owner)) {
        this.err(tgt.start, tgt.end, "cannot assign to an immutable value; it was declared with 'let'", 'immutable-assign', { name: tgt.name, field: true });
      }
    }
    if (tgt.kind === 'Member' && tgt.name === 'length' && tgt.object.$t && isArrayType(tgt.object.$t)) {
      this.err(tgt.start, tgt.end, 'cannot assign to \'length\'; it is read-only (use resize(n) to change the size)', 'readonly-length');
    }
    if (s.value === null) { // ++ / --
      if (targetType && !isNumeric(targetType)) this.err(s.opStart, s.opEnd, `'${s.op}' needs an Int or Float, but this is ${targetType}`, 'type-mismatch');
      return;
    }
    const vt = this.expr(s.value, targetType);
    if (vt === 'Void') { this.err(s.value.start, s.value.end, s.op === '=' ? "a Void value can't be assigned" : `a Void value can't be used in '${s.op}'`, 'void-value'); }
    else if (targetType && vt && this.knownType(targetType)) {
      if (s.op === '=') {
        if (!this.coercible(vt, targetType)) this.err(s.value.start, s.value.end, `cannot assign a ${vt} to a ${targetType} variable${this.hint(vt, targetType)}`, 'type-mismatch', this.castFix(vt, targetType));
      } else {
        const bin = s.op[0];
        const res = this.arith(bin, targetType, vt);
        if (res === undefined) this.err(s.opStart, s.opEnd, `'${s.op}' cannot be used with ${targetType} and ${vt}`, 'type-mismatch');
        else if (res && !this.coercible(res, targetType)) this.err(s.value.start, s.value.end, `cannot assign a ${res} to a ${targetType} variable${this.hint(res, targetType)}`, 'type-mismatch', this.castFix(res, targetType));
      }
    }
    // definite assignment
    if (tgt.kind === 'Ident' && targetSym && targetSym.needsAssign && s.op === '=') this.da.set.add(targetSym);
  }

  // ---- type helpers ----
  coercible(from, to) {
    if (!from || !to) return true;
    if (from === to) return true;
    if (from === 'Int' && to === 'Float') return true;
    return false;
  }
  hint(from, to) {
    if (from === 'Float' && to === 'Int') return "; use 'as Int' to cut off the decimals";
    if (from === 'String' && isNumeric(to)) return '; use parseInt(...) or parseFloat(...) to read a number from text';
    if (to === 'String' && (isNumeric(from) || from === 'Bool')) return '; use "${x}" or toString(x) to turn it into text';
    return '';
  }

  /** result type of a numeric/string binary op, null = can't tell, undefined = invalid. */
  arith(op, l, r) {
    if (!l || !r) return null;
    if (isNumeric(l) && isNumeric(r)) return l === 'Float' || r === 'Float' ? 'Float' : 'Int';
    if (op === '+' && l === 'String' && r === 'String') return 'String';
    if (this.env.types.has(l.replace(/\[\]/g, '')) || this.env.types.has(r.replace(/\[\]/g, ''))) return null;
    if (isArrayType(l) || isArrayType(r)) return undefined;
    return undefined;
  }

  lookupVar(name) {
    const local = this.scope ? this.scope.lookup(name) : null;
    if (local) return local;
    return this.env.globals.get(name) || null;
  }

  ref(node, sym, access) {
    if (!sym) return;
    this.an.refs.push({ start: node.start, end: node.end, sym, access: access || 'read' });
    if (sym.reads !== undefined) {
      if (access === 'write') sym.writes++; else sym.reads++;
    }
    node.$sym = sym;
  }

  // ---- expressions ----
  expr(e, expected, access) {
    const t = this.expr0(e, expected, access);
    e.$t = t;
    return t;
  }

  expr0(e, expected, access) {
    switch (e.kind) {
      case 'Int': return 'Int';
      case 'Float': return 'Float';
      case 'Bool': return 'Bool';
      case 'String': return 'String';
      case 'Paren': return this.expr(e.expr, expected);
      case 'Interp': {
        for (const x of e.exprs) {
          const t = this.expr(x);
          if (t === 'Void') this.err(x.start, x.end, "a Void value can't go inside a string", 'void-value');
        }
        return 'String';
      }
      case 'Self': {
        const v = this.scope && this.scope.lookup('self');
        if (!v) { this.err(e.start, e.end, "'self' can only be used inside a class method", 'self-outside'); return null; }
        this.ref(e, v, 'read');
        return v.type;
      }
      case 'Ident': return this.ident(e, access);
      case 'Unary': {
        const t = this.expr(e.operand);
        if (e.op === 'not') {
          if (t && t !== 'Bool') this.err(e.opStart, e.end, `'not' needs a Bool, but this is ${t}`, 'type-mismatch');
          return 'Bool';
        }
        if (!t) return null;
        if (isNumeric(t)) return t;
        const f = this.findOperator('operator-', [t]);
        if (f === undefined) return null;
        if (f) return f.ret;
        if (this.env.types.has(t)) return null;
        this.err(e.opStart, e.end, `unary '-' cannot be applied to ${t}`, 'type-mismatch');
        return null;
      }
      case 'Binary': return this.binary(e);
      case 'Ternary': {
        const c = this.expr(e.cond);
        if (c && c !== 'Bool') this.err(e.cond.start, e.cond.end, `ternary condition must be Bool, but this is ${c}`, 'type-mismatch');
        const a = this.expr(e.then, expected), b = this.expr(e.else, expected);
        if (a && b && a !== 'Void' && b !== 'Void') {
          if (a === b) return a;
          if (isNumeric(a) && isNumeric(b)) return 'Float';
          this.err(e.opStart, e.end, `ternary branches have incompatible types: ${a} and ${b}`, 'type-mismatch');
          return null;
        }
        return a || b || null;
      }
      case 'Cast': return this.cast(e);
      case 'Call': return this.call(e);
      case 'Index': return this.index(e);
      case 'Member': return this.member(e, access);
      case 'Array': return this.array(e, expected);
      default: return null;
    }
  }

  ident(e, access) {
    const name = e.name;
    const v = this.lookupVar(name);
    if (v) {
      this.ref(e, v, access === 'write' ? 'write' : 'read');
      if (v.needsAssign && access !== 'write' && !this.da.dead && !this.da.set.has(v)) {
        this.err(e.start, e.end, `variable '${name}' is used before being assigned a value`, 'unassigned');
      }
      return v.type || null;
    }
    const k = this.env.constants.get(name);
    if (k) { this.ref(e, k, 'read'); return 'Float'; }
    const fns = this.env.functions.get(name);
    if (fns) { e.$fn = fns; return null; }
    if (this.env.types.has(name)) { this.ref(e, this.env.types.get(name), 'type'); return null; }
    if (this.env.namespaces.has(name)) { return null; }
    // not found
    this.unknownName(e, name);
    return null;
  }

  unknownName(e, name) {
    if (this.an.moduleErrors) return;
    // known library symbol that is just not imported?
    for (const libName of LIBRARY_NAMES) {
      const lib = librarySymbols(libName);
      if (lib.constants.has(name) || lib.functions.has(name) || lib.classes.has(name)) {
        if (!this.env.libs.has(libName)) {
          this.err(e.start, e.end, `unknown name '${name}'; it comes from the "${libName}" library — add: import "${libName}";`, 'missing-import', { library: libName, name });
          return;
        }
      }
    }
    if (LIBRARY_NAMES.includes(name) && !this.env.libs.has(name)) {
      this.diag(e.start, e.end, WARN, `library '${name}' is not imported; add: import "${name}";`, 'missing-import', { library: name, name });
      return;
    }
    const options = [...this.env.constants.keys(), ...this.env.globals.keys(), ...this.env.functions.keys(), ...this.env.types.keys()];
    for (let s = this.scope; s; s = s.parent) options.push(...s.vars.keys());
    const sugg = closest(name, options);
    this.err(e.start, e.end, `unknown name '${name}'${sugg ? `; did you mean '${sugg}'?` : ''}`, 'unknown-name', sugg ? { suggest: sugg } : undefined);
  }

  findOperator(name, argTypes) {
    const cands = (this.env.functions.get(name) || []).filter((f) => f.params.length === argTypes.length);
    if (!cands.length) return null;
    const r = this.resolve(cands, argTypes);
    return r.status === 'ok' ? r.fn : (r.status === 'unknown' ? undefined : null);
  }

  binary(e) {
    const op = e.op;
    if (op === 'and' || op === 'or') {
      const l = this.expr(e.left), r = this.expr(e.right);
      for (const [t, n] of [[l, e.left], [r, e.right]]) {
        if (t && t !== 'Bool') this.err(n.start, n.end, `'${op}' needs Bool on both sides, but this is ${t}`, 'type-mismatch');
      }
      return 'Bool';
    }
    const l = this.expr(e.left), r = this.expr(e.right);
    if (l === 'Void' || r === 'Void') { this.err(e.opStart, e.opEnd, `a Void value can't be used with '${op}'`, 'void-value'); return null; }
    if (op === '==' || op === '!=' || op === '<' || op === '<=' || op === '>' || op === '>=') {
      if (l && r) {
        const lu = this.env.types.has(l.replace(/\[\]/g, '')), ru = this.env.types.has(r.replace(/\[\]/g, ''));
        if (lu || ru) {
          const opName = 'operator' + (op === '!=' ? '==' : op);
          const f = this.findOperator(opName, [l, r]);
          if (f === null && (op !== '==' && op !== '!=')) this.err(e.opStart, e.opEnd, `no ${opName}(${l}, ${r}) is defined`, 'no-operator');
          return 'Bool';
        }
        const ok = l === r || (isNumeric(l) && isNumeric(r));
        if (!ok) this.err(e.opStart, e.opEnd, `cannot compare ${l} with ${r}`, 'type-mismatch');
        else if ((op !== '==' && op !== '!=') && (l === 'Bool')) this.err(e.opStart, e.opEnd, `'${op}' cannot compare Bool values`, 'type-mismatch');
      }
      return 'Bool';
    }
    if (!l || !r) return null;
    const res = this.arith(op, l, r);
    if (res === undefined) {
      let hint = '';
      if (op === '+' && (l === 'String' || r === 'String')) hint = '; use "${x}" to put a value inside text';
      this.err(e.opStart, e.opEnd, `'${op}' cannot be used with ${l} and ${r}${hint}`, 'type-mismatch');
      return null;
    }
    if (res === null) {
      const f = this.findOperator('operator' + op, [l, r]);
      if (f) return f.ret;
      if (f === null) {
        this.err(e.opStart, e.opEnd, `no operator${op}(${l}, ${r}) is defined`, 'no-operator');
      }
      return null;
    }
    return res;
  }

  cast(e) {
    const src = this.expr(e.expr);
    this.checkTypeRef(e.type);
    const target = e.type.name;
    if (!src || !this.knownType(target)) return this.knownType(target) ? target : null;
    if (src === target) return target;
    if (isNumeric(src) && isNumeric(target)) return target;
    if (src === 'Void') return target;
    let msg = `cannot cast ${src} to ${target}`;
    if (src === 'String' && isNumeric(target)) msg += '; use parseInt(...) or parseFloat(...) to read a number from text';
    else if (target === 'String') msg += '; use "${x}" or toString(x) to turn it into text';
    else if (src === 'Bool' || target === 'Bool') msg += '; Bool never converts to or from numbers';
    this.err(e.asStart, e.end, msg, 'type-mismatch');
    return target;
  }

  index(e) {
    const o = this.expr(e.object);
    const i = this.expr(e.index);
    if (!o) return null;
    if (isArrayType(o)) {
      if (i && i !== 'Int') this.err(e.index.start, e.index.end, `an array index must be Int, but this is ${i}`, 'type-mismatch');
      return elemType(o);
    }
    if (this.env.types.has(o)) {
      const f = this.findOperator('operator[]', [o, i]);
      if (f) return f.ret;
      return null;
    }
    if (o === 'Int' || o === 'Float' || o === 'Bool') this.err(e.start, e.end, `a value of type ${o} cannot be indexed`, 'type-mismatch');
    return null;
  }

  array(e, expected) {
    const types = e.elements.map((x) => this.expr(x, expected && isArrayType(expected) ? elemType(expected) : null));
    e.elements.forEach((x, i) => { if (types[i] === 'Void') this.err(x.start, x.end, "a Void value can't be an array element", 'void-value'); });
    if (expected && isArrayType(expected) && this.knownType(expected)) {
      const et = elemType(expected);
      types.forEach((t, i) => {
        if (t && t !== 'Void' && !this.coercible(t, et)) {
          this.err(e.elements[i].start, e.elements[i].end, `array elements must all have the same type: expected ${et}, but this is ${t}`, 'type-mismatch');
        }
      });
      return expected;
    }
    const first = types.find((t) => t && t !== 'Void');
    if (!first) return null;
    types.forEach((t, i) => {
      if (t && t !== 'Void' && t !== first && !(isNumeric(t) && isNumeric(first))) {
        this.err(e.elements[i].start, e.elements[i].end, `array elements must all have the same type: expected ${first}, but this is ${t}`, 'type-mismatch');
      }
    });
    if (types.some((t) => t === 'Float') && types.every((t) => !t || isNumeric(t))) return 'Float[]';
    return first + '[]';
  }

  // ---- member access ----
  namespaceOf(objNode) {
    if (objNode.kind !== 'Ident') return null;
    if (this.lookupVar(objNode.name)) return null;
    return this.env.namespaces.get(objNode.name) || null;
  }

  member(e, access) {
    const ns = this.namespaceOf(e.object);
    if (ns) {
      e.object.$ns = ns;
      this.an.refs.push({ start: e.object.start, end: e.object.end, sym: { kind: 'namespace', name: ns.name, ns, key: 'ns:' + ns.name, builtin: ns.kind === 'library' }, access: 'ns' });
      if (ns.kind === 'library') {
        const c = ns.lib.constants.get(e.name);
        if (c) { this.ref({ start: e.nameStart, end: e.nameEnd }, c, 'read'); e.$sym = c; return 'Float'; }
        if (ns.lib.functions.has(e.name)) { e.$fn = ns.lib.functions.get(e.name); return null; }
        if (ns.lib.classes.has(e.name)) { const t = ns.lib.classes.get(e.name); this.ref({ start: e.nameStart, end: e.nameEnd }, t, 'type'); e.$type = t; return null; }
        const opts = [...ns.lib.constants.keys(), ...ns.lib.functions.keys(), ...ns.lib.classes.keys()];
        this.err(e.nameStart, e.nameEnd, `library '${ns.name}' has no member '${e.name}'${didYouMean(e.name, opts)}`, 'unknown-member', { suggest: closest(e.name, opts) });
        return null;
      }
      // user module
      const d = ns.decls;
      if (d.functions.has(e.name)) { e.$fn = d.functions.get(e.name); return null; }
      if (d.globals.has(e.name)) { const g = d.globals.get(e.name); this.ref({ start: e.nameStart, end: e.nameEnd }, g, 'read'); return g.type; }
      if (d.types.has(e.name)) { const t = d.types.get(e.name); this.ref({ start: e.nameStart, end: e.nameEnd }, t, 'type'); e.$type = t; return null; }
      this.err(e.nameStart, e.nameEnd, `module '${ns.name}' has no member '${e.name}'${didYouMean(e.name, [...d.functions.keys(), ...d.globals.keys(), ...d.types.keys()])}`, 'unknown-member');
      return null;
    }
    const ot = this.expr(e.object);
    if (!ot) return null;
    if (isArrayType(ot)) {
      if (e.name === 'length') return 'Int';
      if (ARRAY_METHODS.some((m) => m.name === e.name)) { e.$arrayMethod = e.name; return null; }
      this.err(e.nameStart, e.nameEnd, `arrays only have a 'length' property; '${e.name}' is not one (use push/pop/insert/remove/resize/concat as methods)`, 'unknown-member');
      return null;
    }
    const t = this.env.types.get(ot);
    if (t) {
      const f = t.fieldMap.get(e.name);
      if (f) {
        if (f.isPrivate && !(this.owner && this.owner.name === t.name)) this.err(e.nameStart, e.nameEnd, `field '${e.name}' of '${t.name}' is private`, 'private');
        this.ref({ start: e.nameStart, end: e.nameEnd }, f, access === 'write' ? 'write' : 'read');
        e.$sym = f;
        return f.type;
      }
      if (t.methods.has(e.name)) { e.$methods = t.methods.get(e.name); e.$ownerType = t; return null; }
      this.err(e.nameStart, e.nameEnd, `'${t.name}' has no field '${e.name}'${didYouMean(e.name, [...t.fieldMap.keys(), ...t.methods.keys()])}`, 'unknown-member', { suggest: closest(e.name, [...t.fieldMap.keys(), ...t.methods.keys()]) });
      return null;
    }
    if (PRIMITIVES.includes(ot)) {
      this.err(e.nameStart, e.nameEnd, `a value of type ${ot} has no members`, 'unknown-member');
    }
    return null;
  }

  // ---- calls ----
  call(e) {
    const argTypes = e.args.map((a) => this.expr(a));
    e.args.forEach((a, i) => { if (argTypes[i] === 'Void') this.err(a.start, a.end, "a Void value can't be passed as an argument", 'void-value'); });
    if (e.typeArgs && e.typeArgs.length) {
      this.err(e.start, e.end, 'generic calls like ask<Int>(...) are not supported yet', 'generic');
      return null;
    }
    const c = e.callee;
    if (c.kind === 'Ident') return this.callIdent(e, c, argTypes);
    if (c.kind === 'Member') return this.callMember(e, c, argTypes);
    this.expr(c);
    return null;
  }

  callIdent(e, c, argTypes) {
    const name = c.name;
    const v = this.lookupVar(name);
    if (v) { this.ref(c, v, 'read'); this.err(e.start, e.end, 'this expression cannot be called', 'not-callable'); return null; }
    const fns = this.env.functions.get(name);
    const type = this.env.types.get(name);
    if (fns && !type) return this.resolveCall(e, c, name, fns, argTypes, null);
    if (type) {
      this.ref(c, type, 'type');
      return this.construct(e, type, argTypes);
    }
    if (this.env.namespaces.has(name)) { this.err(e.start, e.end, 'this expression cannot be called', 'not-callable'); return null; }
    // unknown function
    if (!this.an.moduleErrors) this.unknownFunction(e, c, name);
    return null;
  }

  unknownFunction(e, c, name) {
    for (const libName of LIBRARY_NAMES) {
      const lib = librarySymbols(libName);
      if ((lib.functions.has(name) || lib.classes.has(name)) && !this.env.libs.has(libName)) {
        this.err(c.start, c.end, `unknown function '${name}'; it is in the "${libName}" library — add: import "${libName}";`, 'missing-import', { library: libName, name });
        return;
      }
    }
    const options = [...this.env.functions.keys()].filter((n) => !n.startsWith('operator'));
    const sugg = closest(name, options);
    this.err(c.start, c.end, `unknown function '${name}'${sugg ? `; did you mean '${sugg}'?` : ''}`, 'unknown-function', sugg ? { suggest: sugg } : undefined);
  }

  /** Overload resolution: exact first, then Int -> Float widening, fewest widenings wins. */
  resolve(cands, argTypes) {
    const scored = [];
    let unknown = false;
    for (const f of cands) {
      if (f.params.length !== argTypes.length) continue;
      let cost = 0, ok = true, wild = false;
      for (let i = 0; i < argTypes.length; i++) {
        const a = argTypes[i], p = f.params[i].type;
        if (!a || !p) { wild = true; continue; }
        if (a === p) continue;
        if (a === 'Int' && p === 'Float') { cost++; continue; }
        ok = false; break;
      }
      if (ok) scored.push({ f, cost, wild });
    }
    if (!scored.length) return { status: unknown ? 'unknown' : 'none' };
    scored.sort((a, b) => a.cost - b.cost);
    const best = scored.filter((s) => s.cost === scored[0].cost);
    if (best.length === 1 || best.every((b) => b.f.ret === best[0].f.ret)) {
      if (best.some((b) => b.wild) && best.length > 1) return { status: 'unknown', fn: best[0].f };
      return { status: 'ok', fn: best[0].f, all: best.map((b) => b.f) };
    }
    return { status: 'unknown', fn: null, all: best.map((b) => b.f) };
  }

  resolveCall(e, c, name, cands, argTypes, receiver) {
    const r = this.resolve(cands, argTypes);
    const user = cands.find((f) => !f.builtin) || cands[0];
    this.an.calls.push({ node: e, cands, resolved: r.fn || null, name });
    if (r.status === 'none') {
      const list = cands.map((f) => `${f.name}(${f.params.map((p) => p.type).join(', ')})`).join(', ');
      this.err(c.start, c.end, `no overload of '${name}' matches (${argTypes.map((t) => t || '?').join(', ')}); candidates: ${list}`, 'no-overload');
      this.refCallee(c, user, cands);
      return null;
    }
    if (r.fn) { this.refCallee(c, r.fn, cands); return r.fn.ret; }
    this.refCallee(c, user, cands);
    const rets = new Set(cands.filter((f) => f.params.length === argTypes.length).map((f) => f.ret));
    return rets.size === 1 ? [...rets][0] : null;
  }

  refCallee(c, sym, cands) {
    const node = c.kind === 'Member' ? { start: c.nameStart, end: c.nameEnd } : c;
    const target = cands.find((f) => !f.builtin) || sym;
    if (target) { this.an.refs.push({ start: node.start, end: node.end, sym: sym || target, access: 'call', cands }); }
    c.$fn = cands; c.$sym = sym;
  }

  construct(e, type, argTypes) {
    this.an.calls.push({ node: e, ctor: type, name: type.name });
    if (type.kind === 'struct') {
      if (argTypes.length !== type.fields.length) {
        this.err(e.start, e.end, `'${type.name}' needs ${type.fields.length} value(s), one per field, but got ${argTypes.length}`, 'ctor-arity');
      } else {
        argTypes.forEach((t, i) => {
          const ft = type.fields[i].type;
          if (t && t !== 'Void' && ft && this.knownType(ft) && !this.coercible(t, ft)) {
            this.err(e.args[i].start, e.args[i].end, `field '${type.fields[i].name}' of '${type.name}' is ${ft}, but this value is ${t}${this.hint(t, ft)}`, 'type-mismatch');
          }
        });
      }
      return type.name;
    }
    if (!type.inits.length) {
      if (type.kind === 'class' && argTypes.length) this.err(e.start, e.end, `class '${type.name}' has no 'fn init(...)' but got ${argTypes.length} argument(s)`, 'ctor-arity');
      return type.name;
    }
    const r = this.resolve(type.inits, argTypes);
    if (r.status === 'none') {
      const list = type.inits.map((f) => `${type.name}(${f.params.map((p) => p.type).join(', ')})`).join(', ');
      this.err(e.start, e.end, `no 'init' on '${type.name}' matches (${argTypes.map((t) => t || '?').join(', ')}); candidates: ${list}`, 'no-overload');
    }
    return type.name;
  }

  callMember(e, c, argTypes) {
    const ns = this.namespaceOf(c.object);
    if (ns) {
      c.object.$ns = ns;
      this.an.refs.push({ start: c.object.start, end: c.object.end, sym: { kind: 'namespace', name: ns.name, ns, key: 'ns:' + ns.name, builtin: ns.kind === 'library' }, access: 'ns' });
      let cands = null, type = null;
      if (ns.kind === 'library') { cands = ns.lib.functions.get(c.name); type = ns.lib.classes.get(c.name); }
      else { cands = ns.decls.functions.get(c.name); type = ns.decls.types.get(c.name); }
      if (type) { this.refTypeName(c, type); return this.construct(e, type, argTypes); }
      if (cands) return this.resolveCall(e, c, c.name, cands, argTypes, null);
      const opts = ns.kind === 'library' ? [...ns.lib.functions.keys(), ...ns.lib.classes.keys()] : [...ns.decls.functions.keys(), ...ns.decls.types.keys()];
      this.err(c.nameStart, c.nameEnd, `${ns.kind === 'library' ? 'library' : 'module'} '${ns.name}' has no function '${c.name}'${didYouMean(c.name, opts)}`, 'unknown-function', { suggest: closest(c.name, opts) });
      return null;
    }
    const ot = this.expr(c.object);
    c.$t = null;
    if (!ot) return null;
    if (isArrayType(ot)) return this.arrayMethod(e, c, ot, argTypes);
    const t = this.env.types.get(ot);
    if (t) {
      const methods = t.methods.get(c.name);
      if (c.name === 'init') { this.err(c.nameStart, c.nameEnd, `'init' cannot be called directly; construct with ${t.name}(...)`, 'init-call'); return null; }
      if (!methods) {
        const f = t.fieldMap.get(c.name);
        if (f) { this.err(c.nameStart, c.nameEnd, 'this expression cannot be called', 'not-callable'); return null; }
        this.err(c.nameStart, c.nameEnd, `'${t.name}' has no method '${c.name}'${didYouMean(c.name, [...t.methods.keys()])}`, 'unknown-member', { suggest: closest(c.name, [...t.methods.keys()]) });
        return null;
      }
      if (methods.every((m) => m.isPrivate) && !(this.owner && this.owner.name === t.name)) {
        this.err(c.nameStart, c.nameEnd, `method '${c.name}' of '${t.name}' is private`, 'private');
      }
      const r = this.resolve(methods, argTypes);
      this.an.calls.push({ node: e, cands: methods, resolved: r.fn || null, name: c.name, method: true });
      if (r.status === 'none') {
        const list = methods.map((f) => `${f.name}(${f.params.map((p) => p.type).join(', ')})`).join(', ');
        this.err(c.nameStart, c.nameEnd, `no method '${c.name}' on '${t.name}' matches (${argTypes.map((x) => x || '?').join(', ')}); candidates: ${list}`, 'no-overload');
        this.refCallee(c, methods[0], methods);
        return null;
      }
      this.refCallee(c, r.fn || methods[0], methods);
      return r.fn ? r.fn.ret : (new Set(methods.map((m) => m.ret)).size === 1 ? methods[0].ret : null);
    }
    if (PRIMITIVES.includes(ot)) this.err(c.nameStart, c.nameEnd, `a value of type ${ot} has no methods`, 'unknown-member');
    return null;
  }

  refTypeName(c, type) { this.an.refs.push({ start: c.nameStart, end: c.nameEnd, sym: type, access: 'type' }); }

  arrayMethod(e, c, arrType, argTypes) {
    const m = ARRAY_METHODS.find((x) => x.name === c.name);
    if (!m) {
      this.err(c.nameStart, c.nameEnd, `arrays have no method '${c.name}'${didYouMean(c.name, ARRAY_METHODS.map((x) => x.name))}`, 'unknown-member', { suggest: closest(c.name, ARRAY_METHODS.map((x) => x.name)) });
      return null;
    }
    const et = elemType(arrType);
    this.an.calls.push({ node: e, arrayMethod: m, arrType, name: c.name });
    this.an.refs.push({ start: c.nameStart, end: c.nameEnd, sym: { kind: 'array-method', name: c.name, method: m, arrType, builtin: true, key: 'array:' + c.name }, access: 'call' });
    if (argTypes.length !== m.params.length) {
      this.err(c.nameStart, c.nameEnd, `array method '${c.name}' takes ${m.params.length} argument(s), but got ${argTypes.length}`, 'ctor-arity');
      return m.ret(arrType);
    }
    m.params.forEach((p, i) => {
      const want = p.type === 'T' ? et : p.type === 'T[]' ? arrType : p.type;
      const got = argTypes[i];
      if (got && got !== 'Void' && this.knownType(want) && !this.coercible(got, want)) {
        this.err(e.args[i].start, e.args[i].end, `${c.name} needs a ${want}${p.name === 'index' || p.name === 'size' ? '' : ''}, but got ${got}`, 'type-mismatch');
      }
    });
    return m.ret(arrType);
  }

  // ---- unused ----
  reportUnused() {
    const an = this.an;
    for (const sym of an.symbols) {
      if (sym.kind === 'variable' && sym.isLocal && !sym.isLoopVar && sym.reads === 0 && sym.writes === 0 && !sym.name.startsWith('_')) {
        this.diag(sym.nameStart, sym.nameEnd, HINT, `'${sym.name}' is declared but never used`, 'unused', { name: sym.name, stmtStart: sym.node.start, stmtEnd: sym.node.end }, ['unnecessary']);
      }
    }
    for (const imp of an.imports) {
      if (imp.kind !== 'library' && imp.kind !== 'module') continue;
      if (imp.kind === 'library' && imp.lib === 'prelude') continue;
      const used = an.refs.some((r) => {
        const s = r.sym;
        if (!s) return false;
        if (imp.kind === 'library') {
          if (s.library === imp.lib) return true;
          if (s.kind === 'namespace' && s.name === imp.lib) return true;
          if (s.kind === 'method' && s.library === imp.lib) return true;
          return false;
        }
        const stem = path.basename(imp.resolved, '.byt');
        if (s.kind === 'namespace' && s.name === stem) return true;
        if (s.file && s.file !== this.file) {
          const mod = this.env.modules.find((m) => m.file === imp.resolved);
          return !!mod && (s.file === mod.file || this.host.moduleReaches(imp.resolved, s.file));
        }
        return false;
      });
      if (!used) this.diag(imp.node.start, imp.node.end, HINT, `unused import '${imp.path}'`, 'unused-import', { start: imp.node.start, end: imp.node.end }, ['unnecessary']);
    }
  }
}

function analyze(file, text, host) {
  return new Analyzer(file, text, host).run();
}

module.exports = { analyze, Analysis, Scope, ERR, WARN, HINT };
