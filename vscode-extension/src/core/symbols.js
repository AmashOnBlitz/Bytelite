'use strict';
/** Symbol construction and the declaration environment (what names are visible from a file). */
const { LIBRARIES, PRIMITIVES, formatSig } = require('./stdlib');

const isArrayType = (t) => !!t && t.endsWith('[]');
const elemType = (t) => t.slice(0, -2);
const isNumeric = (t) => t === 'Int' || t === 'Float';
/** Is `t` a nullable wrapper (`T?`)? Arrays themselves are never null in ByteVite. */
const isNullable = (t) => !!t && t.endsWith('?') && !isArrayType(t);
/** Strip the trailing `?` from a nullable type, returning the underlying `T`. */
const unwrapNullable = (t) => (isNullable(t) ? t.slice(0, -1) : t);
/** Wrap any type in a nullable (`T?`); idempotent on already-nullable types. */
const wrapNullable = (t) => (t == null ? t : isNullable(t) ? t : t + '?');

function editDistance(a, b) {
  const m = a.length, n = b.length;
  if (!m) return n; if (!n) return m;
  let prev = Array.from({ length: n + 1 }, (_, j) => j);
  for (let i = 1; i <= m; i++) {
    const cur = [i];
    for (let j = 1; j <= n; j++) {
      cur[j] = Math.min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] === b[j - 1] ? 0 : 1));
    }
    prev = cur;
  }
  return prev[n];
}

/** Closest option to `word`, or '' when nothing is close enough. */
function closest(word, options) {
  let best = '', bd = Infinity;
  for (const o of options) {
    if (!o || o === word) continue;
    const d = editDistance(word.toLowerCase(), o.toLowerCase());
    if (d < bd) { bd = d; best = o; }
  }
  const limit = Math.max(1, Math.min(3, Math.floor(word.length / 3) + (word.length > 3 ? 1 : 0)));
  return bd <= limit ? best : '';
}
const didYouMean = (word, options) => { const c = closest(word, options); return c ? `; did you mean '${c}'?` : ''; };

/** Comment block immediately above `offset` -> markdown-ish doc text. */
function docFor(parsed, offset) {
  const { comments, lineMap } = parsed;
  let line = lineMap.position(offset).line - 1;
  const lines = [];
  for (let i = comments.length - 1; i >= 0; i--) {
    const c = comments[i];
    if (c.end > offset) continue;
    const cEnd = lineMap.position(c.end).line;
    const cStart = lineMap.position(c.start).line;
    if (cEnd !== line) { if (cEnd < line) break; continue; }
    // the comment must be alone on its lines (not trailing other code)
    const before = lineMap.lineText(cStart).slice(0, lineMap.position(c.start).character);
    if (before.trim() !== '') break;
    if (c.kind === 'line') lines.unshift(c.text.replace(/^\/\/\/?\s?/, ''));
    else lines.unshift(...c.text.replace(/^\/\*+\s?/, '').replace(/\s*\*+\/$/, '').split('\n').map((l) => l.replace(/^\s*\*\s?/, '')));
    line = cStart - 1;
  }
  return lines.join('\n').trim();
}

const typeName = (t) => (t ? t.name : null);

function makeFnSym(node, parsed, file, owner) {
  const params = node.params.map((p) => ({ name: p.name, type: typeName(p.type), nameStart: p.nameStart, nameEnd: p.nameEnd }));
  const ret = node.returnType ? node.returnType.name : 'Void';
  const sym = {
    kind: owner ? 'method' : 'function', name: node.name, params, ret, file, node,
    nameStart: node.nameStart, nameEnd: node.nameEnd, start: node.start, end: node.end,
    owner: owner || null, isPrivate: !!node.isPrivate, isOperator: !!node.isOperator, isNative: !!node.isNative,
    doc: parsed ? docFor(parsed, node.start) : '', builtin: false,
  };
  sym.key = owner ? `method:${owner}.${node.name}` : `fn:${node.name}`;
  return sym;
}

function sigKey(sym) { return sym.params.map((p) => p.type).join(','); }
function signatureOf(sym) { return `${sym.owner ? sym.owner + '.' : ''}${sym.name}(${sym.params.map((p) => p.type).join(', ')})`; }
function sigText(sym) {
  const ps = sym.params.map((p) => `${p.name}: ${p.type}`).join(', ');
  if (sym.kind === 'constructor') return `${sym.name}(${ps})`;
  return `${sym.name}(${ps})${sym.owner && sym.name === 'init' ? '' : ' -> ' + sym.ret}`;
}

/** Collect the top-level declarations of one parsed file. */
function collectDecls(parsed, file) {
  const d = { file, imports: [], functions: new Map(), types: new Map(), globals: new Map(), order: [] };
  const add = (map, k, v) => { if (!map.has(k)) map.set(k, []); map.get(k).push(v); };
  for (const node of parsed.ast.body) {
    if (node.kind === 'Import') d.imports.push(node);
    else if (node.kind === 'Function' && node.name) {
      const s = makeFnSym(node, parsed, file, null);
      add(d.functions, s.name, s); d.order.push(s);
    } else if (node.kind === 'TypeDecl' && node.name) {
      const t = {
        kind: node.isClass ? 'class' : 'struct', name: node.name, file, node, nameStart: node.nameStart, nameEnd: node.nameEnd,
        start: node.start, end: node.end, fields: [], fieldMap: new Map(), methods: new Map(), inits: [],
        doc: docFor(parsed, node.start), key: `type:${node.name}`, builtin: false,
      };
      for (const f of node.fields) {
        const fs = {
          kind: 'field', name: f.name, type: typeName(f.type), isVar: f.isVar, isPrivate: f.isPrivate, owner: node.name, file,
          nameStart: f.nameStart, nameEnd: f.nameEnd, start: f.start, end: f.end, node: f, doc: docFor(parsed, f.start),
          key: `field:${node.name}.${f.name}`,
        };
        t.fields.push(fs); if (!t.fieldMap.has(f.name)) t.fieldMap.set(f.name, fs);
      }
      for (const m of node.methods) {
        if (!m.name) continue;
        const ms = makeFnSym(m, parsed, file, node.name);
        if (m.name === 'init') t.inits.push(ms); else add(t.methods, ms.name, ms);
      }
      if (!d.types.has(t.name)) d.types.set(t.name, t);
      d.order.push(t);
    } else if (node.kind === 'VarDecl' && node.name) {
      const v = {
        kind: 'variable', isGlobal: true, name: node.name, type: node.type ? node.type.name : null, mutable: node.isVar, file, node,
        nameStart: node.nameStart, nameEnd: node.nameEnd, start: node.start, end: node.end, doc: docFor(parsed, node.start),
        key: `global:${node.name}`, declEnd: node.end, reads: 0, writes: 0,
      };
      if (!d.globals.has(v.name)) d.globals.set(v.name, v);
      d.order.push(v);
    }
  }
  return d;
}

// ---- library symbols -------------------------------------------------------
const libCache = {};
function librarySymbols(name) {
  if (libCache[name]) return libCache[name];
  const lib = LIBRARIES[name];
  const out = { name, functions: new Map(), constants: new Map(), classes: new Map() };
  for (const f of lib.functions) {
    const list = [];
    for (const sig of f.sigs) {
      list.push({
        kind: 'function', name: f.name, params: sig.params, ret: sig.ret, library: name, builtin: true, doc: f.doc,
        key: `lib:${name}.${f.name}`, file: null,
      });
    }
    out.functions.set(f.name, list);
  }
  for (const c of lib.constants) {
    out.constants.set(c.name, { kind: 'constant', name: c.name, type: 'Float', library: name, builtin: true, doc: c.doc, value: c.value, key: `lib:${name}.${c.name}` });
  }
  for (const c of lib.classes) {
    const t = {
      kind: 'native-class', name: c.name, library: name, builtin: true, doc: c.doc, fields: [], fieldMap: new Map(), methods: new Map(),
      inits: c.constructors.map((s) => ({ kind: 'constructor', name: c.name, params: s.params, ret: c.name, library: name, builtin: true, owner: c.name, doc: c.doc })),
      key: `lib:${name}.${c.name}`, file: null,
    };
    for (const m of c.methods) {
      t.methods.set(m.name, m.sigs.map((s) => ({ kind: 'method', name: m.name, params: s.params, ret: s.ret, library: name, owner: c.name, builtin: true, doc: m.doc, key: `lib:${name}.${c.name}.${m.name}` })));
    }
    out.classes.set(c.name, t);
  }
  libCache[name] = out;
  return out;
}

module.exports = {
  isArrayType, elemType, isNumeric, isNullable, unwrapNullable, wrapNullable,
  editDistance, closest, didYouMean, docFor, makeFnSym, sigKey, signatureOf, sigText,
  collectDecls, librarySymbols, PRIMITIVES, formatSig,
};
