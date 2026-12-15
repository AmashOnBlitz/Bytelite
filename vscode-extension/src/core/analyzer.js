'use strict';
/**
 * Bytevite analyzer: scopes, name resolution, light type inference, flow analysis, diagnostics.
 * It mirrors src/semantic/SemanticAnalyzer.cpp wording. Rule of thumb: when a type is unknown we stay
 * silent — a missed warning is better than a false red squiggle on valid code.
 */
const path = require('path');
const { parse } = require('./parser');
const S = require('./symbols');
const { LIBRARIES, LIBRARY_NAMES, ARRAY_METHODS, PRIMITIVES } = require('./stdlib');

const { isArrayType, elemType, isNumeric, isNullable, unwrapNullable, wrapNullable, didYouMean, closest, collectDecls, librarySymbols, signatureOf } = S;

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
    // Map<variableSym, narrowedType> — populated when entering `if (x != null) { ... }`.
    // Exposed on `an` so typing.js / hover.js / completion.js can read the narrowed type.
    this.narrowed = new Map();
    this.an.narrowed = this.narrowed;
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
    // Build the set of line numbers that already have a parse/lex error, so the analyzer can
    // suppress cascading diagnostics (like `nullable-call` after a misparsed `Int?[]`) on those lines.
    this.parseErrorLines = new Set();
    for (const e of [...parsed.lexErrors, ...parsed.parseErrors]) {
      this.parseErrorLines.add(an.lineMap.position(e.start).line);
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
    // Strip the nullable `?` and any array `[]` suffixes to find the base type.
    const base = name.replace(/\?$/, '').replace(/\[\]/g, '');
    if (base === 'Null') return true;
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
    // `let x = null` at top level is also rejected — must use `var`.
    if (t === 'Null' && !node.isVar && !declared) {
      this.err(node.nameStart, node.nameEnd, `cannot initialize immutable variable '${node.name}' with null; use 'var' instead`, 'null-immutable', { name: node.name, declStart: node.start });
    }
    this.checkInit(node, declared, t);
  }

  walkTypeDecl(node) {
    const t = this.env.types.get(node.name);
    // A class without `fn init(...)` cannot be constructed.
    if (node.isClass && !node.incomplete) {
      const hasInit = node.methods.some((m) => m.name === 'init');
      if (!hasInit) {
        this.err(node.nameStart, node.nameEnd, `class '${node.name}' must declare 'fn init(...)'`, 'class-no-init', { name: node.name, classStart: node.start });
      }
    }
    for (const f of node.fields) {
      if (f.init && !node.isClass) {
        // Struct fields cannot have an initial value: the compiler ignores it and the field silently
        // stays at its type's zero value (0, 0.0, false, "", null). Flag it instead of letting it lie.
        this.owner = null; this.fn = null;
        this.expr(f.init, f.type ? f.type.name : null);   // still walk it so names inside stay resolved
        const zero = { Int: '0', Float: '0.0', Bool: 'false', String: '""' }[f.type && f.type.name] || (f.type && f.type.nullable ? 'null' : 'its zero value');
        this.err(f.eqStart != null ? f.eqStart : f.init.start, f.init.end,
          `struct fields cannot have an initial value: '${f.name}' of '${node.name}' would still start as ${zero}, not this value; remove '= ...' and set it when you create the struct`,
          'struct-field-init', { name: f.name, struct: node.name, removeFrom: f.typeEnd, removeTo: f.init.end });
        continue;
      }
      if (f.init) {
        const declared = f.type ? f.type.name : null;
        this.owner = null; this.fn = null;
        const it = this.expr(f.init, declared);
        // `let f = null` on a struct/class field is the same rule as locals.
        if (it === 'Null' && !f.isVar && !declared) {
          this.err(f.nameStart, f.nameEnd, `cannot initialize immutable field '${f.name}' with null; use 'var' instead`, 'null-immutable', { name: f.name, declStart: f.start });
        }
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
        // Null narrowing: `if (x != null) { ... }` makes `x` a plain `T` inside the then-branch.
        // `if (x == null) { ... } return ...;` narrows the rest of the function (early-exit form).
        const savedNarrowed = new Map(this.narrowed);
        this.applyNullNarrowing(s.cond, /*truthy*/true);
        const before = this.cloneDA();
        this.scopedBody(s.then);
        // Restore the narrowed map for the else branch.
        this.narrowed = savedNarrowed;
        const afterThen = this.da;
        this.da = before;
        if (s.else) {
          // In the else branch, `x != null` was false → `x` is narrowed to Null (or stays T?).
          this.applyNullNarrowing(s.cond, /*truthy*/false);
          this.scopedBody(s.else);
          this.narrowed = savedNarrowed;
        }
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

  /** Walk a condition expression and populate `this.narrowed` based on its truth value.
   *  - `x != null` (truthy) → `x : T`
   *  - `x == null` (truthy) → `x : Null`
   *  - `not (x == null)` → `x : T`
   *  - `x != null and y != null` → both `x : T` and `y : T`
   *  - `x != null or y != null` → no narrowing (either could be null)
   */
  applyNullNarrowing(cond, truthy) {
    if (!cond) return;
    const narrow = (e, type) => {
      if (e && e.kind === 'Ident') {
        const v = this.lookupVar(e.name);
        if (v && v.type && isNullable(v.type)) this.narrowed.set(v, type);
      }
    };
    if (cond.kind === 'Paren') return this.applyNullNarrowing(cond.expr, truthy);
    if (cond.kind === 'Unary' && cond.op === 'not') return this.applyNullNarrowing(cond.operand, !truthy);
    if (cond.kind === 'Binary') {
      if (truthy && (cond.op === 'and')) {
        // Both sides must be true.
        this.applyNullNarrowing(cond.left, true);
        this.applyNullNarrowing(cond.right, true);
        return;
      }
      if (!truthy && (cond.op === 'or')) {
        // Both sides must be false.
        this.applyNullNarrowing(cond.left, false);
        this.applyNullNarrowing(cond.right, false);
        return;
      }
      // truthy && (or), falsy && (and), falsy && (or) — can't narrow.
      if (cond.op === '==' || cond.op === '!=') {
        const l = cond.left, r = cond.right;
        // Identify which side is the nullable identifier and which is null.
        const lIsIdent = l && l.kind === 'Ident';
        const rIsIdent = r && r.kind === 'Ident';
        const lIsNull = l && l.kind === 'Null';
        const rIsNull = r && r.kind === 'Null';
        if (lIsIdent && rIsNull) {
          // `x == null` truthy → x is Null; `x != null` truthy → x is T.
          const t = (cond.op === '==') === truthy ? 'Null' : unwrapNullable(this.lookupVar(l.name)?.type || '');
          narrow(l, t === '' ? null : t);
        } else if (rIsIdent && lIsNull) {
          const t = (cond.op === '==') === truthy ? 'Null' : unwrapNullable(this.lookupVar(r.name)?.type || '');
          narrow(r, t === '' ? null : t);
        }
      }
    }
  }

  varDecl(s) {
    if (s.incomplete && !s.name) return;
    this.checkTypeRef(s.type);
    const declared = s.type ? s.type.name : null;
    let t = null;
    if (s.init) t = this.expr(s.init, declared);
    // `let x = null` is rejected: the compiler forces `var` here so the variable can later
    // hold a non-null value (a `let` could never be reassigned to anything but null).
    if (s.init && t === 'Null' && !s.isVar && !declared) {
      this.err(s.nameStart, s.nameEnd, `cannot initialize immutable variable '${s.name}' with null; use 'var' instead`, 'null-immutable', { name: s.name, declStart: s.start });
    }
    this.checkInit(s, declared, t);
    if (s.init && !declared && s.init.kind === 'Array' && s.init.elements.length === 0) {
      this.err(s.init.start, s.init.end, `cannot infer the element type of []; write the type: var ${s.name}: Int[] = [];`, 'infer-array');
    }
    // Default initialization: `var x: Int;` (no init) is now valid; the compiler fills in the
    // type's default value (0 for Int, 0.0 for Float, false for Bool, "" for String, null for T?).
    // Classes and function-typed locals still need an explicit initializer.
    let type = declared && this.knownType(declared) ? declared : (declared ? null : (t && t !== 'Void' ? t : null));
    if (declared && !this.knownType(declared)) type = null;
    const sym = this.declareLocal('variable', s.name, s.nameStart, s.nameEnd, type, s.isVar, s, s.end);
    sym.inferred = !declared; sym.hasInit = !!s.init;
    if (s.init) this.da.set.add(sym);
    else if (s.isVar && declared) {
      // OK — the variable has a default value. Don't track it as needs-assign anymore.
    } else if (!s.isVar) {
      // `let x;` is still an error, caught earlier by the parser.
    }
  }

  checkInit(s, declared, t) {
    if (!s.init) return;
    if (t === 'Void') { this.err(s.init.start, s.init.end, `cannot initialize '${s.name}' with a Void value`, 'void-value'); return; }
    // `null` into a non-nullable, non-var binding: the compiler says "cannot initialize ... with null; use T? or var".
    if (t === 'Null' && declared && !isNullable(declared) && declared !== 'Null') {
      // Allow `var x: SomeClass? = null;` etc. The `isNullable(declared)` test above already lets those through.
      this.err(s.init.start, s.init.end, `cannot initialize '${s.name}' (${declared}) with null; use '${declared}?' or 'var'`, 'type-mismatch');
      return;
    }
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
        this.err(tgt.start, tgt.end, `cannot change a field of '${tgt.object.name || 'this value'}' from outside; it was declared with 'let'`, 'immutable-assign', { name: tgt.name, field: true });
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
        if (res === undefined) this.err(s.opStart, s.opEnd, `operator '${s.op}' cannot be applied to ${targetType} and ${vt}`, 'type-mismatch');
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
    // `null` is assignable to any nullable type (`T?`) or to `var` (handled by caller).
    if (from === 'Null' && isNullable(to)) return true;
    // A plain `T` widens to `T?`.
    if (!isNullable(from) && isNullable(to) && unwrapNullable(to) === from) return true;
    // An `Int` widens to `Float?`.
    if (from === 'Int' && to === 'Float?') return true;
    // Element-level widening for arrays: Int[] -> Float[] stays invalid (array covariance is unsound),
    // but Int? -> Int?? is a no-op and T[] -> T[]? widens to nullable-array-of-T.
    if (!isNullable(from) && isNullable(to) && isArrayType(unwrapNullable(to)) && unwrapNullable(to) === from) return true;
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
      case 'Null': return 'Null';
      case 'Paren': return this.expr(e.expr, expected);
      case 'Interp': {
        for (const x of e.exprs) {
          const t = this.expr(x);
          // `null` and `T?` interpolate as their string form (e.g. "null" or the value).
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
        // Ternary with null/T?/T: `cond ? a : null` is T?, `cond ? null : b` is T?, `cond ? T? : T` is T?.
        if (a === 'Null' && b && b !== 'Void') return wrapNullable(b);
        if (b === 'Null' && a && a !== 'Void') return wrapNullable(a);
        if (a && b && a !== 'Void' && b !== 'Void') {
          if (a === b) return a;
          // T? and T unify to T?.
          if (isNullable(a) && unwrapNullable(a) === b) return a;
          if (isNullable(b) && unwrapNullable(b) === a) return b;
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
      case 'SafeMember': return this.safeMember(e, access);
      case 'Array': return this.array(e, expected);
      case 'NamedInit': return this.namedInit(e, expected);
      default: return null;
    }
  }

  ident(e, access) {
    const name = e.name;
    const v = this.lookupVar(name);
    if (v) {
      this.ref(e, v, access === 'write' ? 'write' : 'read');
      // The compiler no longer reports "used before being assigned"; default initialization
      // (var x: Int;) gives every typed local a value. Skip the old check entirely.
      // Null narrowing: inside a `if (x != null) { ... }` block we report the narrowed type.
      const narrowed = this.narrowed.get(v) || v.type || null;
      return narrowed;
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
    if (op === '??') {
      const l = this.expr(e.left), r = this.expr(e.right);
      // `a ?? b`: if `a` is `T?`, result is `T` (since b is the fallback). If `a` is non-nullable
      // the compiler still accepts it (always picks a), and the result is `a`'s type.
      if (l === 'Null') {
        // `null ?? b` is just `b`.
        return r || null;
      }
      if (l && isNullable(l)) {
        const inner = unwrapNullable(l);
        // b must be compatible with the unwrapped T (or also nullable).
        if (r && r !== 'Void' && r !== 'Null' && this.knownType(inner) && !this.coercible(r, inner) && !this.coercible(r, l)) {
          this.err(e.right.start, e.right.end, `cannot use ${r} as the fallback of ${l}; expected ${inner}`, 'type-mismatch');
        }
        return inner;
      }
      // Non-nullable LHS: `??` is a no-op but still legal. Result type is LHS.
      if (l && r && r !== 'Void' && r !== 'Null' && this.knownType(l) && !this.coercible(r, l)) {
        this.err(e.right.start, e.right.end, `cannot use ${r} as the fallback of ${l}; expected ${l}`, 'type-mismatch');
      }
      return l || r || null;
    }
    const l = this.expr(e.left), r = this.expr(e.right);
    if (l === 'Void' || r === 'Void') { this.err(e.opStart, e.opEnd, `a Void value can't be used with '${op}'`, 'void-value'); return null; }
    if (op === '==' || op === '!=' || op === '<' || op === '<=' || op === '>' || op === '>=') {
      // `null == null`, `null == T?`, `T? == T?` etc. are valid equality checks (yield Bool).
      if (op === '==' || op === '!=') {
        if (l === 'Null' || r === 'Null') {
          // `null == x` is fine when x is nullable or also null.
          const other = l === 'Null' ? r : l;
          if (other && other !== 'Null' && !isNullable(other) && this.knownType(other)) {
            // Comparing null with a non-nullable T is an error: T can never be null.
            this.err(e.opStart, e.opEnd, `cannot compare null with ${other} (it can never be null)`, 'type-mismatch');
          }
          return 'Bool';
        }
        // T? == T? is OK; T? == T is OK (auto-narrow); T == T? is OK.
        if (l && r && isNullable(l) && unwrapNullable(l) === r) return 'Bool';
        if (l && r && isNullable(r) && unwrapNullable(r) === l) return 'Bool';
        if (l && r && isNullable(l) && isNullable(r) && unwrapNullable(l) === unwrapNullable(r)) return 'Bool';
      }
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
    // T? as T? / T as T? / T? as T are all valid (narrowing/widening nullability).
    if (isNullable(src) || isNullable(target)) {
      if (unwrapNullable(src) === unwrapNullable(target)) return target;
      if (src === 'Null' && isNullable(target)) return target;
    }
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
          this.err(e.elements[i].start, e.elements[i].end, `an array of ${et} cannot hold a value of type ${t}`, 'type-mismatch');
        }
      });
      return expected;
    }
    const first = types.find((t) => t && t !== 'Void');
    if (!first) return null;
    types.forEach((t, i) => {
      if (t && t !== 'Void' && t !== first && !(isNumeric(t) && isNumeric(first))) {
        this.err(e.elements[i].start, e.elements[i].end, `an array of ${first} cannot hold a value of type ${t}`, 'type-mismatch');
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
    // Member access on a nullable T? must use `?.` — `a.b` on `a: T?` is an error.
    if (isNullable(ot) && ot !== 'Null') {
      // Suppress cascades when there was a parse error nearby on this line.
      if (this.parseErrorLines && this.parseErrorLines.has(an_lineOf(this.an, e.dotStart))) return null;
      this.err(e.dotStart, e.nameEnd, `cannot access member '${e.name}' on nullable type '${ot}'; use '?.'`, 'nullable-member', { name: e.name, type: ot, dotStart: e.dotStart, dotEnd: e.dotStart + 1 });
      // Still try to resolve the member against the unwrapped type so the editor can offer completions/refs.
      const inner = unwrapNullable(ot);
      const t = inner && this.env.types.get(inner);
      if (t) {
        const f = t.fieldMap.get(e.name);
        if (f) { e.$sym = f; return f.type; }
        if (t.methods.has(e.name)) { e.$methods = t.methods.get(e.name); e.$ownerType = t; return null; }
      }
      return null;
    }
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

  // ---- null-safe member access ----
  /** `a?.b` — narrows `a` to its underlying type for the lookup, then wraps the result in `?`. */
  safeMember(e, access) {
    // Suppress cascades: if the previous statement had a parse error, skip nullable-call diagnostics
    // that would just be noise (e.g. after `Int?[]` was misparsed).
    if (this.parseErrorLines && this.parseErrorLines.has(an_lineOf(this.an, e.dotStart))) return null;
    const ot = this.expr(e.object);
    if (!ot) return null;
    if (ot === 'Null') return 'Null';
    if (!isNullable(ot)) {
      // `a?.b` on a non-nullable `a`: still legal (just always picks `a.b`), result is wrapNullable(field type).
      // Don't error — the compiler accepts it.
    }
    const inner = unwrapNullable(ot);
    if (inner && isArrayType(inner)) {
      // `.length` on a nullable array: `arr?.length` -> Int?.
      if (e.name === 'length') return wrapNullable('Int');
      if (ARRAY_METHODS.some((m) => m.name === e.name)) { e.$arrayMethod = e.name; return null; }
      this.err(e.nameStart, e.nameEnd, `arrays only have a 'length' property; '${e.name}' is not one (use push/pop/insert/remove/resize/concat as methods)`, 'unknown-member');
      return null;
    }
    const t = inner && this.env.types.get(inner);
    if (t) {
      const f = t.fieldMap.get(e.name);
      if (f) {
        if (f.isPrivate && !(this.owner && this.owner.name === t.name)) this.err(e.nameStart, e.nameEnd, `field '${e.name}' of '${t.name}' is private`, 'private');
        this.ref({ start: e.nameStart, end: e.nameEnd }, f, access === 'write' ? 'write' : 'read');
        e.$sym = f;
        // Result of `?.` is always nullable.
        return wrapNullable(f.type);
      }
      if (t.methods.has(e.name)) { e.$methods = t.methods.get(e.name); e.$ownerType = t; return null; }
      this.err(e.nameStart, e.nameEnd, `'${t.name}' has no field '${e.name}'${didYouMean(e.name, [...t.fieldMap.keys(), ...t.methods.keys()])}`, 'unknown-member', { suggest: closest(e.name, [...t.fieldMap.keys(), ...t.methods.keys()]) });
      return null;
    }
    if (inner && PRIMITIVES.includes(inner)) {
      this.err(e.nameStart, e.nameEnd, `a value of type ${inner} has no members`, 'unknown-member');
    }
    return null;
  }

  // ---- named struct/class initializer ----
  /** `Name { field: value, ... }` — partial initialization of a struct or class. */
  namedInit(e, expected) {
    const nameTok = e.head;
    const type = this.env.types.get(nameTok.name);
    if (!type) {
      // Treat an unknown name as a regular identifier reference so users still get the
      // "unknown name" diagnostic from ident() if applicable.
      this.ident(nameTok, 'read');
      if (!this.env.namespaces.has(nameTok.name)) {
        this.err(nameTok.start, nameTok.end, `unknown type '${nameTok.name}'`, 'unknown-type');
      }
      return null;
    }
    this.ref({ start: nameTok.start, end: nameTok.end }, type, 'type');
    e.$type = type;
    if (type.kind === 'native-class') {
      // Library classes use positional constructors; named init doesn't apply.
      this.err(nameTok.start, nameTok.end, `'${type.name}' is a library class; use ${type.name}(...), not a named initializer`, 'named-init-not-struct');
      return type.name;
    }
    if (type.kind === 'class') {
      // Named init on a class is only valid if the class has a default init (zero fields filled).
      // The compiler still allows `P { a: 1 }` for classes too, matching positional partial init.
    }
    const seen = new Map();
    for (const fld of e.fields) {
      const f = type.fieldMap.get(fld.name);
      if (!f) {
        const opts = type.fields.map((x) => x.name);
        this.err(fld.nameStart, fld.nameEnd, `'${type.name}' has no field '${fld.name}'${didYouMean(fld.name, opts)}`, 'unknown-field', { suggest: closest(fld.name, opts) });
        this.expr(fld.value);
        continue;
      }
      if (seen.has(fld.name)) {
        this.err(fld.nameStart, fld.nameEnd, `field '${fld.name}' is set more than once in this initializer`, 'dup-field', { firstStart: seen.get(fld.name) });
        this.expr(fld.value);
        continue;
      }
      seen.set(fld.name, fld.nameStart);
      const vt = this.expr(fld.value, f.type);
      if (vt && vt !== 'Void' && f.type && this.knownType(f.type) && !this.coercible(vt, f.type)) {
        this.err(fld.value.start, fld.value.end, `field '${fld.name}' of '${type.name}' is ${f.type}, but this value is ${vt}${this.hint(vt, f.type)}`, 'type-mismatch');
      }
    }
    // For a class, every field that wasn't named and has no default initializer must be supplied.
    if (type.kind === 'class') {
      for (const f of type.fields) {
        if (!seen.has(f.name) && !f.node.init) {
          this.err(nameTok.start, nameTok.end, `class '${type.name}' is missing field '${f.name}' in this initializer (it has no default value)`, 'missing-field', { name: f.name, type: type.name, classStart: type.node.start });
        }
      }
    }
    // Structs accept partial init: missing fields default to their own default value (0, "", null, etc.).
    this.an.calls.push({ node: e, ctor: type, name: type.name, named: true });
    return type.name;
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
      // Partial init is valid: missing fields default to their own default value (0 for Int, etc.).
      // The compiler therefore reports `needs at most N value(s)` only when there are too many.
      if (argTypes.length > type.fields.length) {
        this.err(e.start, e.end, `'${type.name}' needs at most ${type.fields.length} value(s), one per field, but got ${argTypes.length}`, 'ctor-arity');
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
    // Calling a method on a nullable receiver is an error: `p.foo()` where `p: P?` must use `p?.foo()`.
    if (isNullable(ot) && ot !== 'Null') {
      if (this.parseErrorLines && this.parseErrorLines.has(an_lineOf(this.an, c.object.end))) return null;
      this.err(c.dotStart || c.object.end, c.nameEnd, `cannot call method '${c.name}' on nullable type '${ot}'; use '?.'`, 'nullable-call', { name: c.name, type: ot, dotStart: c.dotStart, dotEnd: (c.dotStart || c.object.end) + 1 });
      return null;
    }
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

/** Helper used by the nullable suppression: which line is `offset` on, in this analysis? */
function an_lineOf(an, offset) {
  return an.lineMap.position(offset).line;
}

module.exports = { analyze, Analysis, Scope, ERR, WARN, HINT };
