'use strict';
/**
 * Whitespace-only formatter. It never adds, removes or reorders tokens, so it cannot change what a
 * program means (the test-suite verifies the token stream is identical before and after).
 */
const { tokenize } = require('./lexer');

const VALUE_END = new Set(['ident', 'int', 'float', 'string', 'strend', ')', ']', 'self', 'true', 'false', 'null', 'Int', 'Float', 'Bool', 'String', 'Void']);
const KW_SPACE_BEFORE_PAREN = new Set(['if', 'while', 'for', 'and', 'or', 'not', 'return', 'in', 'as', 'else']);
const BINARY = new Set(['+', '-', '*', '/', '%', '=', '==', '!=', '<', '<=', '>', '>=', '+=', '-=', '*=', '/=', 'and', 'or', 'as', 'in', '->', '?', '??']);

function format(text, opts = {}) {
  const indentUnit = opts.insertSpaces === false ? '\t' : ' '.repeat(opts.tabSize || 4);
  const maxBlank = opts.maxBlankLines ?? 1;
  const eol = text.includes('\r\n') ? '\r\n' : '\n';
  const lex = tokenize(text);
  if (lex.errors.some((e) => /unterminated/.test(e.message))) return text; // refuse to touch broken strings/comments

  // merge tokens and comments in source order
  const items = [];
  for (const t of lex.tokens) if (t.type !== 'eof') items.push({ ...t, isComment: false });
  for (const c of lex.comments) items.push({ type: c.kind === 'line' ? 'lcomment' : 'bcomment', value: c.text, start: c.start, end: c.end, isComment: true });
  items.sort((a, b) => a.start - b.start);

  // generic-call angle brackets: ident < Type[] > (
  const generic = new Set();
  const nonc = items.filter((i) => !i.isComment);
  for (let k = 0; k < nonc.length; k++) {
    if (nonc[k].type === 'ident' && nonc[k + 1] && nonc[k + 1].type === '<') {
      let j = k + 2;
      if (nonc[j] && ['Int', 'Float', 'Bool', 'String', 'ident'].includes(nonc[j].type)) {
        j++;
        while (nonc[j] && nonc[j].type === '[' && nonc[j + 1] && nonc[j + 1].type === ']') j += 2;
        if (nonc[j] && nonc[j].type === '>' && nonc[j + 1] && nonc[j + 1].type === '(') { generic.add(nonc[k + 1].start); generic.add(nonc[j].start); }
      }
    }
  }

  const lineOf = (off) => { let n = 0; for (let i = 0; i < off; i++) if (text[i] === '\n') n++; return n; };
  // precomputed line index for speed
  const lineStarts = [0];
  for (let i = 0; i < text.length; i++) if (text[i] === '\n') lineStarts.push(i + 1);
  const lineIdx = (off) => { let lo = 0, hi = lineStarts.length - 1; while (lo < hi) { const m = (lo + hi + 1) >> 1; if (lineStarts[m] <= off) lo = m; else hi = m - 1; } return lo; };

  let out = '';
  let depth = 0;
  let prev = null;             // previous item
  let prevSig = null;          // previous non-comment token
  let ternary = 0;
  let parenDepth = 0;
  const headerStack = [];      // parens belonging to if/while/for headers: depth at which they close
  let bodyIndent = 0;          // pending single-statement-body indentation levels
  let pendingBodyFrom = null;  // marks "next statement is an unbraced body"
  let interpDepth = 0;
  let consumedUntil = -1;

  const indentStr = (n) => indentUnit.repeat(Math.max(0, n));

  for (let idx = 0; idx < items.length; idx++) {
    const it = items[idx];
    if (it.start < consumedUntil) continue;

    // string with interpolation: copy verbatim through its matching strend
    let raw = it.value;
    let endOff = it.end;
    if (it.type === 'strstart') {
      let d = 1, j = idx + 1;
      while (j < items.length && d > 0) {
        if (!items[j].isComment) { if (items[j].type === 'strstart') d++; else if (items[j].type === 'strend') d--; }
        j++;
      }
      endOff = items[j - 1].end;
      raw = text.slice(it.start, endOff);
      consumedUntil = endOff;
    }

    const effType = it.type === 'strstart' ? 'string' : it.type;
    const newlines = prev ? (lineIdx(it.start) - lineIdx(prev.end > prev.start ? prev.end - 1 : prev.end)) : 0;
    // line-leading?
    if (!prev) {
      out += indentStr(depth) + raw;
    } else if (newlines > 0 && !(prev.type === 'lcomment' && false)) {
      const blank = Math.min(maxBlank, Math.max(0, newlines - 1));
      out += eol.repeat(1 + blank);
      // indentation
      let level = depth;
      if (effType === '}') level = Math.max(0, depth - 1);
      if (pendingBodyFrom !== null && effType !== '{' && !it.isComment) { level += 1; }
      else if (prevSig && !it.isComment && effType !== '{' && effType !== '}' && !['{', '}', ';'].includes(prevSig.type) && pendingBodyFrom === null && !(prev.isComment && ['{', '}', ';'].includes(prevSig.type)) && prevSig.type !== 'else' && !(prevSig.type === ')' && prevSig.header) && prevSig.type !== ':' ) {
        level += 1; // wrapped expression continuation
      }
      out += indentStr(level) + raw;
    } else {
      out += spaceBetween(prev, prevSig, it, effType) + raw;
    }

    // ---- state updates ----
    if (!it.isComment) {
      if (effType === '(') {
        parenDepth++;
        if (prevSig && (prevSig.type === 'if' || prevSig.type === 'while' || prevSig.type === 'for')) headerStack.push({ depth: parenDepth });
      } else if (effType === ')') {
        const h = headerStack[headerStack.length - 1];
        if (h && h.depth === parenDepth) { headerStack.pop(); it.header = true; }
        parenDepth = Math.max(0, parenDepth - 1);
      } else if (effType === '{') depth++;
      else if (effType === '}') depth = Math.max(0, depth - 1);
      else if (effType === '?') {
        // Only bump ternary counter if this `?` is the ternary operator, not the nullable type marker.
        const prevNonComment = items.slice(0, idx).reverse().find((x) => !x.isComment);
        if (!isTypeMarker(prevNonComment)) ternary++;
      }
      else if (effType === ':' && ternary > 0 && prevIsTernaryColon(items, idx, ternary)) { ternary--; it.ternaryColon = true; }

      // unbraced body tracking
      if (pendingBodyFrom !== null) pendingBodyFrom = null;
      const nxt = items.slice(idx + 1).find((x) => !x.isComment);
      if ((effType === ')' && it.header) || (effType === 'else' && nxt && nxt.type !== 'if' && nxt.type !== '{')) {
        if (nxt && nxt.type !== '{' && lineIdx(nxt.start) > lineIdx(it.end - 1)) pendingBodyFrom = idx;
      }
      prevSig = it;
      if (effType === ';' && parenDepth > 0) { /* for(;;) header */ }
    }
    prev = { ...it, end: endOff };
  }

  let res = out.replace(/[ \t]+$/gm, '');
  if (!res.endsWith(eol)) res += eol;
  // Safety net: formatting must never change the program. If it did, hand the text back untouched.
  const sigOf = (t) => { const r = tokenize(t); return r.tokens.map((x) => x.type + ':' + x.value).join('|') + '#' + r.comments.map((c) => c.text).join('|'); };
  if (sigOf(res) !== sigOf(text)) return text;
  return res;

  function prevIsTernaryColon() { return true; }

  function spaceBetween(a, aSig, b, bt) {
    if (a.isComment) return a.type === 'lcomment' ? ' ' : ' ';
    if (b.type === 'lcomment' || b.type === 'bcomment') return ' ';
    const at = a.type === 'strstart' ? 'string' : a.type, t = bt;
    if (t === ';' || t === ',' || t === ')' || t === ']' || t === '.' || t === '..' || t === '?.') return t === ')' && at === '(' ? '' : '';
    if (at === '.' || at === '..' || at === '?.' || at === '(' || at === '[') return '';
    if (t === '++' || t === '--') return '';
    if (at === '{' && t === '}') return '';
    if (generic.has(b.start) || generic.has(a.start)) return '';
    if (t === '(') {
      if (KW_SPACE_BEFORE_PAREN.has(at)) return ' ';
      if (VALUE_END.has(at) || at === 'ident' || at === 'operator' || ['+', '-', '*', '/', '%', '==', '<', '<=', '>', '>=', ']'].includes(at) && prevWasOperatorKw(a)) return '';
      if (at === ']' || at === ')') return '';
      return ' ';
    }
    if (t === '[') {
      if (VALUE_END.has(at) || at === ']') return '';
      return ' ';
    }
    if (t === ':') return b.ternaryColon === true || ternaryColonAhead(b) ? ' ' : '';
    if (at === ':') return ' ';
    if (at === '++' || at === '--') return ' ';
    if (t === '-' || at === '-') {
      if (at === '-' && isUnary(a)) return '';
      return ' ';
    }
    if (at === 'not') return ' ';
    if (t === '??') return ' ';
    if (at === '??') return ' ';
    // Nullable type marker: `T?` has no space on either side, matching the language's syntax.
    if (t === '?' && isTypeMarker(a)) return '';
    if (at === '?' && isTypeMarker(items.find((x) => x.start === a.start - 1) || { type: '', value: '', start: a.start - 1 })) return '';
    return ' ';
  }

  function prevWasOperatorKw(a) { return a.type === 'ident' || a.type === ']'; }
  function ternaryColonAhead(b) { return ternary > 0 && inTernary(b); }
  function inTernary() { return ternary > 0; }
  /** A `?` is the nullable type marker (not the ternary operator) when the token right before it
   *  is a type-like token (primitive, uppercase identifier, or `]` for arrays). */
  function isTypeMarker(a) {
    if (!a) return false;
    const at = a.type;
    if (['Int', 'Float', 'Bool', 'String', 'Void'].includes(at)) return true;
    if (at === ']') return true; // T[]?
    if (at === 'ident' && /^[A-Z]/.test(a.value || '')) return true;
    return false;
  }
  /** Heuristic: a `?` already classified as a type marker by `isTypeMarker` is NOT a ternary operator.
   *  Used only to decide whether to swallow the space after it. */
  function isTernaryQuestionMark(q) {
    // If we're inside a ternary expression and this `?` was counted as one, treat it as ternary.
    // (The state machine above only bumps `ternary` for non-type-marker `?`s, so this check is consistent.)
    return false;
  }
  function isUnary(minusItem) {
    // a '-' is unary when the token before it can't end a value
    const i = items.findIndex((x) => x.start === minusItem.start);
    for (let j = i - 1; j >= 0; j--) {
      if (items[j].isComment) continue;
      const tt = items[j].type === 'strstart' ? 'string' : items[j].type;
      return !VALUE_END.has(tt);
    }
    return true;
  }
}

module.exports = { format };
