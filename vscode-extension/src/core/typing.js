'use strict';
/**
 * Typing helpers: they work on the text *around the cursor*, so they keep working while the line
 * you're typing is still broken (`player.history.` has no valid parse yet).
 */
const { ARRAY_METHODS, PRIMITIVES } = require('./stdlib');
const { isArrayType, elemType, isNullable, unwrapNullable, wrapNullable } = require('./symbols');

const isId = (c) => !!c && /[A-Za-z0-9_]/.test(c);

/** Is the end of `prefix` (one line of code) inside a string, a comment, or plain code? */
function stringState(prefix) {
  const stack = [];                 // 'str' | 'interp' (depth counted in braces)
  let inStr = false, interpDepth = [];
  for (let i = 0; i < prefix.length; i++) {
    const c = prefix[i];
    if (inStr) {
      if (c === '\\') { i++; continue; }
      if (c === '"') { inStr = false; continue; }
      if (c === '$' && prefix[i + 1] === '{') { interpDepth.push(1); inStr = false; i++; stack.push('interp'); }
      continue;
    }
    if (c === '/' && prefix[i + 1] === '/') return 'comment';
    if (c === '"') { inStr = true; continue; }
    if (interpDepth.length) {
      if (c === '{') interpDepth[interpDepth.length - 1]++;
      else if (c === '}') {
        interpDepth[interpDepth.length - 1]--;
        if (interpDepth[interpDepth.length - 1] === 0) { interpDepth.pop(); stack.pop(); inStr = true; }
      }
    }
  }
  return inStr ? 'string' : 'code';
}

/**
 * The expression that ends right before `end` (an offset). `end` usually points at a '.' or '('.
 * Walks backwards over identifiers, `.`, `?.`, `(...)` and `[...]`, so `p.history.length().foo(1)[2]`
 * and `p?.history.length()` both work.
 */
function chainBefore(text, end) {
  let i = end - 1;
  const skipWs = () => { while (i >= 0 && /[ \t]/.test(text[i])) i--; };
  let start = null;
  for (;;) {
    skipWs();
    const c = text[i];
    if (c === ')' || c === ']') {
      const open = c === ')' ? '(' : '[';
      let depth = 0;
      for (; i >= 0; i--) {
        if (text[i] === c) depth++;
        else if (text[i] === open) { depth--; if (depth === 0) break; }
      }
      if (i < 0) return null;
      start = i; i--;
      skipWs();
      const c2 = text[i];
      // After a `)` or `]`, the next thing back can be `.`, `?.`, or an identifier (for calls/indexes).
      if (c2 === '.' || (c2 === '?' && text[i - 1] === '.')) { i--; if (text[i] === '.') i--; continue; }
      if (c2 === ')' || c2 === ']' || isId(c2)) continue;
      break;
    }
    if (isId(c)) {
      while (i >= 0 && isId(text[i])) i--;
      start = i + 1;
      skipWs();
      // `?.` consumes both chars; `.` consumes one.
      if (text[i] === '.' && text[i - 1] === '?') { i -= 2; continue; }
      if (text[i] === '.') { i--; continue; }
      break;
    }
    break;
  }
  if (start === null) return null;
  return text.slice(start, end).trim();
}

/** Split a chain into steps: { k: 'id'|'call'|'index'|'paren'|'safeMember', v, argc, inner }. */
function steps(chain) {
  const out = [];
  let i = 0;
  const grab = (open, close) => {
    let depth = 0, j = i;
    for (; j < chain.length; j++) {
      if (chain[j] === '"') { j++; while (j < chain.length && chain[j] !== '"') { if (chain[j] === '\\') j++; j++; } continue; }
      if (chain[j] === open) depth++;
      else if (chain[j] === close) { depth--; if (depth === 0) break; }
    }
    const inner = chain.slice(i + 1, j);
    i = j + 1;
    return inner;
  };
  const countArgs = (inner) => {
    if (!inner.trim()) return 0;
    let n = 1, depth = 0;
    for (let j = 0; j < inner.length; j++) {
      const c = inner[j];
      if (c === '"') { j++; while (j < inner.length && inner[j] !== '"') { if (inner[j] === '\\') j++; j++; } }
      else if ('([{'.includes(c)) depth++;
      else if (')]}'.includes(c)) depth--;
      else if (c === ',' && depth === 0) n++;
    }
    return n;
  };
  while (i < chain.length) {
    const c = chain[i];
    if (/\s/.test(c)) { i++; continue; }
    // `?.` — null-safe member access step.
    if (c === '?' && chain[i + 1] === '.') {
      i += 2;
      let j = i;
      while (j < chain.length && isId(chain[j])) j++;
      out.push({ k: 'safeMember', v: chain.slice(i, j) });
      i = j;
      continue;
    }
    if (c === '.') { i++; continue; }
    if (c === '(') {
      const inner = grab('(', ')');
      out.push(out.length ? { k: 'call', argc: countArgs(inner) } : { k: 'paren', inner });
    } else if (c === '[') { grab('[', ']'); out.push({ k: 'index' }); }
    else if (isId(c)) { let j = i; while (j < chain.length && isId(chain[j])) j++; out.push({ k: 'id', v: chain.slice(i, j) }); i = j; }
    else return null;
  }
  return out;
}

const pickOverload = (list, argc) => {
  if (!list || !list.length) return null;
  return list.find((f) => f.params && f.params.length === argc) || list[0];
};

/**
 * Work out what a chain evaluates to at `offset`.
 * Returns { type } (a type name, maybe `Int[]`), { ns } (a library or module), { typeRef } (a type used
 * as a name, like `Player` in `Player(...)`), or null when we can't tell.
 */
function resolveChain(an, offset, chain) {
  if (!chain) return null;
  const st = steps(chain);
  if (!st || !st.length) return null;
  const env = an.env;
  const locals = an.visibleLocals(offset);
  let cur = null;     // { type } | { ns } | { typeRef } | { fns, owner? } | null
  let first = true;
  // Tracks whether the *current* receiver was reached via a `?.` step. If so, the final
  // result of the chain is wrapped in `?`, matching the compiler's null-safe semantics.
  let becameNullable = false;
  for (let n = 0; n < st.length; n++) {
    const s = st[n];
    if (first) {
      first = false;
      if (s.k === 'paren') { cur = resolveChain(an, offset, s.inner.trim()); if (!cur) return null; continue; }
      if (s.k !== 'id') return null;
      const name = s.v;
      if (name === 'self') { const v = locals.get('self'); if (!v || !v.type) return null; cur = { type: v.type }; continue; }
      if (locals.has(name)) {
        const v = locals.get(name);
        if (!v.type) return null;
        // Honor null narrowing: inside `if (x != null) { ... }`, `x` is plain `T`.
        const narrowed = an.narrowed && an.narrowed.get(v);
        cur = { type: narrowed || v.type };
        continue;
      }
      if (env.globals.has(name)) { const g = env.globals.get(name); if (!g.type) return null; cur = { type: g.type }; continue; }
      if (env.namespaces.has(name) && !env.types.has(name)) { cur = { ns: env.namespaces.get(name) }; continue; }
      if (env.types.has(name)) { cur = { typeRef: env.types.get(name) }; continue; }
      if (env.functions.has(name)) { cur = { fns: env.functions.get(name) }; continue; }
      if (env.constants.has(name)) { cur = { type: 'Float' }; continue; }
      return null;
    }
    if (!cur) return null;
    if (s.k === 'safeMember') {
      // `?.x` — from here on, the chain result becomes nullable.
      becameNullable = true;
      if (cur.type) {
        let t = cur.type;
        // Unwrap nullable to look up the underlying type, then re-wrap the result.
        if (isNullable(t)) t = unwrapNullable(t);
        if (isArrayType(t)) {
          if (s.v === 'length') { cur = { type: 'Int' }; continue; }
          const m = ARRAY_METHODS.find((x) => x.name === s.v);
          if (!m) return null;
          cur = { arr: t, method: m };
          continue;
        }
        const def = env.types.get(t);
        if (!def) return null;
        const f = def.fieldMap.get(s.v);
        if (f) { if (!f.type) return null; cur = { type: f.type }; continue; }
        if (def.methods.has(s.v)) { cur = { fns: def.methods.get(s.v) }; continue; }
        return null;
      }
      return null;
    }
    if (s.k === 'id') {
      if (cur.ns) {
        const ns = cur.ns;
        if (ns.kind === 'library') {
          if (ns.lib.constants.has(s.v)) cur = { type: 'Float' };
          else if (ns.lib.functions.has(s.v)) cur = { fns: ns.lib.functions.get(s.v) };
          else if (ns.lib.classes.has(s.v)) cur = { typeRef: ns.lib.classes.get(s.v) };
          else return null;
        } else {
          const d = ns.decls;
          if (d.functions.has(s.v)) cur = { fns: d.functions.get(s.v) };
          else if (d.globals.has(s.v)) { const g = d.globals.get(s.v); cur = g.type ? { type: g.type } : null; }
          else if (d.types.has(s.v)) cur = { typeRef: d.types.get(s.v) };
          else return null;
        }
        if (!cur) return null;
        continue;
      }
      if (cur.type) {
        let t = cur.type;
        // After a `?.` step, cur.type may still be the unwrapped type. Keep `becameNullable`
        // as the source of truth for whether the final result is nullable.
        if (isArrayType(t)) {
          if (s.v === 'length') { cur = { type: 'Int' }; continue; }
          const m = ARRAY_METHODS.find((x) => x.name === s.v);
          if (!m) return null;
          cur = { arr: t, method: m }; continue;
        }
        const def = env.types.get(t);
        if (!def) return null;
        const f = def.fieldMap.get(s.v);
        if (f) { if (!f.type) return null; cur = { type: f.type }; continue; }
        if (def.methods.has(s.v)) { cur = { fns: def.methods.get(s.v) }; continue; }
        return null;
      }
      return null;
    }
    if (s.k === 'call') {
      if (cur.fns) { const f = pickOverload(cur.fns, s.argc); cur = f && f.ret && f.ret !== 'Void' ? { type: f.ret } : null; }
      else if (cur.method) {
        const et = elemType(cur.arr);
        const ret = cur.method.sig.split('->')[1].trim().replace(/\bT\b/g, et);
        cur = ret === 'Void' ? null : { type: ret };
      } else if (cur.typeRef) cur = { type: cur.typeRef.name };
      else return null;
      if (!cur) return null;
      continue;
    }
    if (s.k === 'index') {
      if (cur.type && isArrayType(cur.type)) { cur = { type: elemType(cur.type) }; continue; }
      return null;
    }
    return null;
  }
  // Apply nullable wrapping at the end if we crossed a `?.` step.
  if (becameNullable && cur && cur.type) cur = { type: wrapNullable(cur.type) };
  if (cur.ns || (cur.type && cur.type !== 'Void')) return cur;
  if (cur.typeRef) return { type: cur.typeRef.name, staticRef: true };
  return null;
}

/**
 * What kind of place is `offset` in? 'top' (file level), 'type' (inside a class/struct body but outside a
 * method) or 'stmt' (inside a function). Also reports the enclosing type's name.
 */
function contextAt(tokens, offset) {
  const stack = [];   // { kind: 'type'|'fn'|'block', name }
  let last = 0;       // index of the first token of the current statement
  for (let i = 0; i < tokens.length; i++) {
    const t = tokens[i];
    if (t.start >= offset) break;
    if (t.type === ';' || t.type === '}') { if (t.type === '}') stack.pop(); last = i + 1; continue; }
    if (t.type === '{') {
      let kind = 'block', name = null, depth = 0;
      for (let j = i - 1; j >= last; j--) {
        const u = tokens[j];
        if (u.type === ')') depth++;
        else if (u.type === '(') depth--;
        if (depth > 0) continue;
        if (u.type === 'Class' || u.type === 'Struct') { kind = 'type'; name = tokens[j + 1] ? tokens[j + 1].value : null; break; }
        if (u.type === 'fn' || u.value === 'operator') { kind = 'fn'; break; }
      }
      stack.push({ kind, name });
      last = i + 1;
    }
  }
  const top = stack[stack.length - 1];
  let typeName = null;
  for (let i = stack.length - 1; i >= 0; i--) if (stack[i].kind === 'type') { typeName = stack[i].name; break; }
  const kind = !top ? 'top' : top.kind === 'type' ? 'type' : 'stmt';
  return { kind, typeName, depth: stack.length };
}

/** Find the call the cursor sits inside: { open, argIndex } or null. */
function enclosingCall(text, offset) {
  let depth = 0, commas = 0;
  for (let i = offset - 1; i >= 0; i--) {
    const c = text[i];
    if (c === '\n') { /* calls may span lines */ }
    if (c === ')' || c === ']' || c === '}') depth++;
    else if (c === '(' || c === '[' || c === '{') {
      if (depth === 0) { if (c === '(') return { open: i, argIndex: commas }; return null; }
      depth--;
    } else if (c === ',' && depth === 0) commas++;
    else if (c === ';' && depth === 0) return null;
  }
  return null;
}

module.exports = { stringState, chainBefore, resolveChain, contextAt, enclosingCall, steps, isId };
