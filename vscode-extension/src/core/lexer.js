'use strict';
/**
 * Bytevite lexer. Mirrors src/frontend/Lexer.cpp so the editor agrees with the compiler.
 * Pure Node: no VS Code dependency.
 *
 * Token.type is the literal text for keywords/punctuation ('let', '->', '..'),
 * or one of: ident int float string strstart strmid strend error eof
 */

const KEYWORDS = new Set([
  'let', 'var', 'fn', 'if', 'else', 'for', 'while', 'in', 'break', 'continue', 'return', 'import',
  'Int', 'Float', 'Bool', 'String', 'Void', 'true', 'false', 'and', 'or', 'not',
  'native', 'as', 'Struct', 'Class', 'self', 'operator', 'private', 'null',
]);

const TYPE_KEYWORDS = new Set(['Int', 'Float', 'Bool', 'String', 'Void']);

const isAlpha = (c) => (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c === '_';
const isDigit = (c) => c >= '0' && c <= '9';

function tokenize(text) {
  const tokens = [];
  const comments = [];
  const errors = [];
  const n = text.length;
  let i = 0;
  const interp = []; // brace-depth stack for ${ ... }

  const err = (start, end, msg) => errors.push({ start, end, message: msg });
  const push = (type, start, end) => {
    tokens.push({ type, value: text.slice(start, end), start, end });
  };

  // Scans string text. `fromBrace` = we are resuming after the '}' that closed an interpolation.
  function scanString(start, fromBrace) {
    while (i < n && text[i] !== '\n' && text[i] !== '\r') {
      const ch = text[i];
      if (ch === '"') {
        i++;
        push(fromBrace ? 'strend' : 'string', start, i);
        return;
      }
      if (ch === '\\') {
        const escStart = i;
        i++;
        if (i >= n || text[i] === '\n' || text[i] === '\r') break;
        const e = text[i];
        if (!'ntr0\\"$'.includes(e)) err(escStart, i + 1, 'invalid escape sequence');
        i++;
      } else if (ch === '$' && text[i + 1] === '{') {
        i += 2;
        interp.push(0);
        push(fromBrace ? 'strmid' : 'strstart', start, i);
        return;
      } else {
        i++;
      }
    }
    push('error', start, i);
    err(start, Math.max(i, start + 1), 'unterminated string');
  }

  while (i < n) {
    const c = text[i];

    // trivia
    if (c === ' ' || c === '\t' || c === '\r' || c === '\n') { i++; continue; }
    if (c === '/' && text[i + 1] === '/') {
      const s = i;
      while (i < n && text[i] !== '\n') i++;
      let e = i;
      if (text[e - 1] === '\r') e--;
      comments.push({ kind: 'line', start: s, end: e, text: text.slice(s, e) });
      continue;
    }
    if (c === '/' && text[i + 1] === '*') {
      const s = i;
      i += 2;
      let closed = false;
      while (i < n) {
        if (text[i] === '*' && text[i + 1] === '/') { i += 2; closed = true; break; }
        i++;
      }
      comments.push({ kind: 'block', start: s, end: i, text: text.slice(s, i) });
      if (!closed) err(s, s + 2, 'unterminated block comment');
      continue;
    }

    const start = i;
    const nxt = text[i + 1];

    if (isAlpha(c)) {
      i++;
      while (i < n && (isAlpha(text[i]) || isDigit(text[i]))) i++;
      const word = text.slice(start, i);
      if (KEYWORDS.has(word)) tokens.push({ type: word, value: word, start, end: i });
      else tokens.push({ type: 'ident', value: word, start, end: i });
      continue;
    }

    if (isDigit(c)) {
      let type = 'int';
      i++;
      while (i < n && isDigit(text[i])) i++;
      if (text[i] === '.' && isDigit(text[i + 1] || '')) {
        type = 'float';
        i++;
        while (i < n && isDigit(text[i])) i++;
      }
      if (i < n && isAlpha(text[i])) {
        while (i < n && (isAlpha(text[i]) || isDigit(text[i]))) i++;
        push('error', start, i);
        err(start, i, 'invalid numeric literal');
        continue;
      }
      push(type, start, i);
      continue;
    }

    switch (c) {
      case '"': i++; scanString(start, false); continue;
      case '+': i += nxt === '+' || nxt === '=' ? 2 : 1; push(text.slice(start, i), start, i); continue;
      case '-': i += nxt === '-' || nxt === '=' || nxt === '>' ? 2 : 1; push(text.slice(start, i), start, i); continue;
      case '*': case '/': case '=': case '<': case '>':
        i += nxt === '=' ? 2 : 1; push(text.slice(start, i), start, i); continue;
      case '%': case '(': case ')': case '[': case ']': case ',': case ':': case ';':
        i++; push(c, start, i); continue;
      case '?':
        // Like the compiler's lexer: peek at the character after '?'. '?.' is a single
        // token, '??' is a single token, anything else is the lone ternary '?'.
        if (nxt === '.') { i += 2; push('?.', start, i); continue; }
        if (nxt === '?') { i += 2; push('??', start, i); continue; }
        i++; push('?', start, i); continue;
      case '!':
        if (nxt === '=') { i += 2; push('!=', start, i); }
        else { i++; push('error', start, i); err(start, i, "unexpected '!' (use 'not' for logical negation)"); }
        continue;
      case '.':
        if (nxt === '.') { i += 2; push('..', start, i); } else { i++; push('.', start, i); }
        continue;
      case '{':
        if (interp.length) interp[interp.length - 1]++;
        i++; push('{', start, i); continue;
      case '}':
        i++;
        if (interp.length) {
          if (interp[interp.length - 1] > 0) { interp[interp.length - 1]--; push('}', start, i); }
          else { interp.pop(); scanString(start, true); }
        } else push('}', start, i);
        continue;
      case '&':
        if (nxt === '&') { i += 2; push('error', start, i); err(start, i, "unexpected '&&' (use 'and' for logical and)"); continue; }
        break;
      case '|':
        if (nxt === '|') { i += 2; push('error', start, i); err(start, i, "unexpected '||' (use 'or' for logical or)"); continue; }
        break;
      default: break;
    }

    i++;
    push('error', start, i);
    err(start, i, `unexpected character "${c}"`);
  }

  if (interp.length) err(n, n, 'unterminated interpolation');
  tokens.push({ type: 'eof', value: '', start: n, end: n });
  return { tokens, comments, errors };
}

/** Offset <-> (line, column) helper, all 0-based. */
class LineMap {
  constructor(text) {
    this.text = text;
    this.starts = [0];
    for (let i = 0; i < text.length; i++) if (text[i] === '\n') this.starts.push(i + 1);
  }
  get lineCount() { return this.starts.length; }
  position(offset) {
    let lo = 0, hi = this.starts.length - 1;
    while (lo < hi) {
      const mid = (lo + hi + 1) >> 1;
      if (this.starts[mid] <= offset) lo = mid; else hi = mid - 1;
    }
    return { line: lo, character: offset - this.starts[lo] };
  }
  offset(line, character) {
    if (line < 0) return 0;
    if (line >= this.starts.length) return this.text.length;
    return Math.min(this.starts[line] + character, this.lineEnd(line));
  }
  lineStart(line) { return this.starts[Math.max(0, Math.min(line, this.starts.length - 1))]; }
  lineEnd(line) {
    if (line >= this.starts.length - 1) return this.text.length;
    let e = this.starts[line + 1] - 1;
    if (this.text[e - 1] === '\r') e--;
    return e;
  }
  lineText(line) { return this.text.slice(this.lineStart(line), this.lineEnd(line)); }
}

module.exports = { tokenize, LineMap, KEYWORDS, TYPE_KEYWORDS };
