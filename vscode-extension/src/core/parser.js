'use strict';
/**
 * ByteVite parser. A tolerant port of src/frontend/Parser.cpp:
 * same grammar, same error messages, same panic-mode recovery, but every node carries
 * source offsets and half-written declarations are kept so the editor still knows about them.
 */
const { tokenize } = require('./lexer');

class ParseFailure extends Error {}

const LEVELS = [
  ['?'], ['??'], ['or'], ['and'], ['==', '!='], ['<', '<=', '>', '>='], ['+', '-'], ['*', '/', '%'],
];
const MAX_DEPTH = 100;
const TYPE_TOKENS = new Set(['Int', 'Float', 'Bool', 'String']);
const ASSIGN_OPS = new Set(['=', '+=', '-=', '*=', '/=']);
const OVERLOADABLE = new Set(['+', '-', '*', '/', '%', '==', '<', '<=', '>', '>=']);

class Parser {
  constructor(tokens) {
    this.toks = tokens.filter((t) => t.type !== 'error'); // lexer already reported those
    if (!this.toks.length || this.toks[this.toks.length - 1].type !== 'eof') {
      const e = tokens[tokens.length - 1];
      this.toks.push({ type: 'eof', value: '', start: e ? e.end : 0, end: e ? e.end : 0 });
    }
    this.pos = 0;
    this.depth = 0;
    this.blockDepth = 0;
    this.panic = false;
    this.errors = [];
    this.partial = null;
  }

  // ---- token helpers ----
  get cur() { return this.toks[this.pos]; }
  get prev() { return this.toks[Math.max(0, this.pos - 1)]; }
  atEnd() { return this.cur.type === 'eof'; }
  check(t) { return this.cur.type === t; }
  checkAhead(o, t) { const x = this.toks[this.pos + o]; return !!x && x.type === t; }
  advance() { if (!this.atEnd()) this.pos++; return this.prev; }
  match(...ts) { for (const t of ts) if (this.check(t)) { this.advance(); return true; } return false; }

  addError(start, end, message) {
    if (this.panic) return;
    this.errors.push({ start, end: Math.max(end, start + 1), message });
    this.panic = true;
  }
  fail(tok, msg) {
    this.addError(tok.start, tok.end, msg);
    throw new ParseFailure(msg);
  }
  expect(type, msg) {
    if (this.check(type)) return this.advance();
    return this.fail(this.cur, msg);
  }
  expectSemicolon(msg) {
    if (this.check(';')) { this.advance(); return; }
    const last = this.prev;
    this.addError(last.end, last.end + 1, msg); // reported right after the previous token, like the compiler
    throw new ParseFailure(msg);
  }

  // ---- program ----
  parseProgram() {
    const body = [];
    while (!this.atEnd()) {
      const sp = this.pos, sd = this.depth, sb = this.blockDepth;
      try {
        if (this.check('fn') || this.check('native')) body.push(this.parseFunction());
        else if (this.check('struct') || this.check('class')) body.push(this.parseTypeDecl());
        else if (this.check('import')) body.push(this.parseImport());
        else if (this.check('let') || this.check('var')) body.push(this.declaration());
        else this.fail(this.cur, 'statements must be inside a function');
      } catch (e) {
        if (!(e instanceof ParseFailure)) throw e;
        if (this.partial) { body.push(this.partial); this.partial = null; }
        this.recover(sp, sd, sb);
      }
    }
    return { kind: 'Program', body, start: 0, end: this.cur.end };
  }

  recover(sp, sd, sb) {
    this.depth = sd;
    this.blockDepth = sb;
    if (this.pos === sp && !this.atEnd()) this.advance();
    this.synchronize();
    this.panic = false;
  }

  synchronize() {
    let braces = 0;
    const stops = new Set(['let', 'var', 'if', 'while', 'for', 'fn', 'return', 'break', 'native',
      'struct', 'class', 'import', 'private', 'continue']);
    while (!this.atEnd()) {
      if (braces === 0 && this.pos > 0 && this.prev.type === ';') return;
      if (braces === 0 && stops.has(this.cur.type)) return;
      if (this.check('{')) { braces++; this.advance(); continue; }
      if (this.check('}')) {
        if (braces > 0) { braces--; this.advance(); continue; }
        if (this.blockDepth > 0) return;
        this.advance();
        return;
      }
      this.advance();
    }
  }

  // ---- declarations ----
  parseImport() {
    const kw = this.advance();
    if (!this.check('string')) this.fail(this.cur, 'import needs a plain string path, like import "math";');
    const p = this.advance();
    this.expectSemicolon('expected \';\' after import');
    return {
      kind: 'Import', path: unescape(p.value.slice(1, -1)),
      pathStart: p.start, pathEnd: p.end, start: kw.start, end: this.prev.end,
    };
  }

  parseType(allowVoid) {
    const t = this.cur;
    let base;
    if (TYPE_TOKENS.has(t.type) || t.type === 'ident') { base = t.value; this.advance(); }
    else if (allowVoid && t.type === 'Void') { this.advance(); return { kind: 'TypeRef', name: 'Void', base: 'Void', dims: 0, nullable: false, start: t.start, end: t.end, baseEnd: t.end }; }
    else this.fail(t, 'expected a type name');
    const baseEnd = t.end;
    let dims = 0;
    while (this.check('[')) {
      this.advance();
      this.expect(']', "expected ']' in array type");
      dims++;
    }
    // T? or T[]? — nullable wrapper, allowed on any type (including arrays).
    let nullable = false;
    if (this.check('?')) { this.advance(); nullable = true; }
    const name = base + '[]'.repeat(dims) + (nullable ? '?' : '');
    return { kind: 'TypeRef', name, base, dims, nullable, start: t.start, end: this.prev.end, baseEnd };
  }

  declaration() {
    const kw = this.advance();
    const isVar = kw.type === 'var';
    const node = { kind: 'VarDecl', isVar, name: '', nameStart: kw.end, nameEnd: kw.end, type: null, init: null, start: kw.start, end: kw.end, incomplete: true };
    this.partial = node;
    const nameTok = this.expect('ident', 'expected a variable name');
    node.name = nameTok.value; node.nameStart = nameTok.start; node.nameEnd = nameTok.end;
    if (this.match(':')) node.type = this.parseType(false);
    if (this.match('=')) node.init = this.expression();
    else if (!isVar) this.fail(nameTok, `immutable variable '${nameTok.value}' must be initialized`);
    else if (!node.type) this.fail(nameTok, `cannot infer type of '${nameTok.value}': add a type or an initializer`);
    this.expectSemicolon("expected ';' after declaration");
    node.end = this.prev.end;
    node.incomplete = false;
    this.partial = null;
    return node;
  }

  parseFunction(isMember = false) {
    let isNative = false;
    const startTok = this.cur;
    if (this.check('native')) {
      this.advance(); isNative = true;
      if (!this.check('fn')) this.fail(this.cur, "expected 'fn' after 'native'");
    }
    const kw = this.advance(); // fn
    let name, nameStart, nameEnd, isOperator = false;
    if (this.check('operator')) {
      const op = this.advance();
      isOperator = true; nameStart = op.start;
      name = this.parseOperatorName();
      nameEnd = this.prev.end;
    } else {
      const t = this.expect('ident', 'expected a function name');
      name = t.value; nameStart = t.start; nameEnd = t.end;
    }
    const fn = {
      kind: 'Function', name, nameStart, nameEnd, isNative, isOperator, isPrivate: false, isMethod: isMember,
      params: [], returnType: null, body: null, start: startTok.start, end: nameEnd, incomplete: true,
      kwStart: kw.start,
    };
    this.partial = fn;
    this.expect('(', "expected '(' after function name");
    fn.parenStart = this.prev.start;
    if (!this.check(')')) {
      do {
        const p = this.expect('ident', 'expected a parameter name');
        this.expect(':', "expected ':' after parameter name");
        const type = this.parseType(false);
        fn.params.push({ name: p.value, nameStart: p.start, nameEnd: p.end, type });
      } while (this.match(','));
    }
    this.expect(')', "expected ')' after parameters");
    fn.parenEnd = this.prev.end;
    if (name === 'init') {
      fn.returnType = null; fn.implicitVoid = true;
      if (this.check('->')) { this.advance(); fn.returnType = this.parseType(true); }
    } else {
      this.expect('->', `function '${name}' needs a return type: add '-> type'`);
      fn.returnType = this.parseType(true);
    }
    if (isNative) this.expectSemicolon("expected ';' after native function");
    else {
      if (!this.check('{')) this.fail(this.cur, "expected '{' before function body");
      fn.body = this.parseBlock();
    }
    fn.end = this.prev.end;
    fn.incomplete = false;
    this.partial = null;
    return fn;
  }

  parseOperatorName() {
    const t = this.cur;
    if (OVERLOADABLE.has(t.type)) { this.advance(); return 'operator' + t.value; }
    if (this.match('[')) { this.expect(']', "expected ']' in 'operator[]'"); return 'operator[]'; }
    return this.fail(t, 'this operator cannot be overloaded');
  }

  parseTypeDecl() {
    const kw = this.advance();
    const isClass = kw.type === 'class';
    const nameTok = this.expect('ident', 'expected a type name');
    const decl = {
      kind: 'TypeDecl', isClass, name: nameTok.value, nameStart: nameTok.start, nameEnd: nameTok.end,
      fields: [], methods: [], start: kw.start, end: nameTok.end, incomplete: true,
    };
    this.partial = decl;
    this.expect('{', "expected '{' after type name");
    decl.bodyStart = this.prev.start;
    this.blockDepth++;
    while (!this.check('}') && !this.atEnd()) {
      const sp = this.pos, sd = this.depth, sb = this.blockDepth;
      const savedPartial = this.partial;
      try {
        const privTok = this.check('private') ? this.advance() : null;
        if (this.check('fn')) {
          if (!isClass) this.fail(this.cur, 'structs cannot have methods; use a class');
          const m = this.parseFunction(true);
          m.isPrivate = !!privTok; if (privTok) m.start = privTok.start;
          m.owner = decl.name;
          decl.methods.push(m);
        } else if (this.check('let') || this.check('var')) {
          const f = this.parseField(!!privTok, privTok);
          decl.fields.push(f);
        } else this.fail(this.cur, 'expected a field or a method');
        this.partial = savedPartial;
      } catch (e) {
        if (!(e instanceof ParseFailure)) throw e;
        // keep half-written members
        const p = this.partial;
        if (p && p !== decl) {
          if (p.kind === 'Function') { p.owner = decl.name; decl.methods.push(p); }
          else if (p.kind === 'Field') decl.fields.push(p);
        }
        this.partial = savedPartial;
        this.recover(sp, sd, sb);
      }
    }
    this.partial = decl;
    this.expect('}', "expected '}' to close type body");
    this.blockDepth--;
    decl.end = this.prev.end;
    decl.incomplete = false;
    this.partial = null;
    return decl;
  }

  parseField(isPrivate, privTok) {
    const kw = this.advance();
    const f = {
      kind: 'Field', isVar: kw.type === 'var', isPrivate, name: '', nameStart: kw.end, nameEnd: kw.end,
      type: null, init: null, start: privTok ? privTok.start : kw.start, end: kw.end, incomplete: true,
    };
    this.partial = f;
    const nameTok = this.expect('ident', 'expected a field name');
    f.name = nameTok.value; f.nameStart = nameTok.start; f.nameEnd = nameTok.end;
    this.expect(':', "expected ':' after field name (fields need a type)");
    f.type = this.parseType(false);
    f.typeEnd = this.prev.end;
    if (this.match('=')) { f.eqStart = this.prev.start; f.init = this.expression(); }
    this.expectSemicolon("expected ';' after field");
    f.end = this.prev.end;
    f.incomplete = false;
    this.partial = null;
    return f;
  }

  // ---- statements ----
  statement() {
    if (++this.depth > MAX_DEPTH) this.fail(this.cur, 'statements are nested too deeply');
    let r;
    const t = this.cur.type;
    if (t === 'let' || t === 'var') r = this.declaration();
    else if (t === 'if') r = this.parseIf();
    else if (t === 'while') r = this.parseWhile();
    else if (t === '{') r = this.parseBlock();
    else if (t === 'fn' || t === 'native') this.fail(this.cur, 'functions can only be declared at the top level');
    else if (t === 'return') r = this.parseReturn();
    else if (t === 'break') r = this.parseJump('Break', "expected ';' after break");
    else if (t === 'continue') r = this.parseJump('Continue', "expected ';' after continue");
    else if (t === 'for') r = this.parseFor();
    else if (t === 'struct' || t === 'class') this.fail(this.cur, 'structs and classes can only be declared at the top level');
    else if (t === 'import') this.fail(this.cur, 'imports can only appear at the top level');
    else r = this.simpleStatement(true);
    this.depth--;
    return r;
  }

  body() {
    if (this.check('let') || this.check('var')) this.fail(this.cur, 'declaration is not allowed here, use braces');
    return this.statement();
  }

  simpleStatement(expectSemi) {
    const target = this.expression();
    if (ASSIGN_OPS.has(this.cur.type)) {
      const op = this.advance();
      if (!isPlace(target)) this.fail(op, 'invalid assignment target');
      const value = this.expression();
      if (expectSemi) this.expectSemicolon("expected ';' after expression");
      return { kind: 'Assign', op: op.value, opStart: op.start, opEnd: op.end, target, value, start: target.start, end: this.prev.end };
    }
    if (this.check('++') || this.check('--')) {
      const op = this.advance();
      if (!isPlace(target)) this.fail(op, 'invalid increment/decrement target');
      if (expectSemi) this.expectSemicolon("expected ';' after expression");
      return { kind: 'Assign', op: op.value, opStart: op.start, opEnd: op.end, target, value: null, start: target.start, end: this.prev.end };
    }
    if (expectSemi) this.expectSemicolon("expected ';' after expression");
    return { kind: 'ExprStmt', expr: target, start: target.start, end: this.prev.end };
  }

  parseBlock() {
    const open = this.advance();
    this.blockDepth++;
    const stmts = [];
    while (!this.check('}') && !this.atEnd()) {
      const sp = this.pos, sd = this.depth, sb = this.blockDepth;
      try { stmts.push(this.statement()); }
      catch (e) {
        if (!(e instanceof ParseFailure)) throw e;
        if (this.partial && this.partial.kind === 'VarDecl') { stmts.push(this.partial); }
        this.partial = null;
        this.recover(sp, sd, sb);
      }
    }
    const closed = this.check('}');
    this.expect('}', "expected '}' to close block");
    this.blockDepth--;
    return { kind: 'Block', body: stmts, start: open.start, end: this.prev.end, closed };
  }

  parseIf() {
    const kw = this.advance();
    this.expect('(', "expected '(' after 'if'");
    const cond = this.expression();
    this.expect(')', "expected ')' after condition");
    const then = this.body();
    let els = null;
    if (this.match('else')) els = this.body();
    return { kind: 'If', cond, then, else: els, start: kw.start, end: this.prev.end };
  }

  parseWhile() {
    const kw = this.advance();
    this.expect('(', "expected '(' after 'while'");
    const cond = this.expression();
    this.expect(')', "expected ')' after condition");
    const body = this.body();
    return { kind: 'While', cond, body, start: kw.start, end: this.prev.end };
  }

  parseReturn() {
    const kw = this.advance();
    let value = null;
    if (!this.check(';')) value = this.expression();
    this.expectSemicolon("expected ';' after return");
    return { kind: 'Return', value, start: kw.start, end: this.prev.end };
  }

  parseJump(kind, msg) {
    const kw = this.advance();
    this.expectSemicolon(msg);
    return { kind, start: kw.start, end: this.prev.end };
  }

  parseFor() {
    const kw = this.advance();
    this.expect('(', "expected '(' after 'for'");
    if (this.check('var') && this.checkAhead(2, 'in')) {
      const varTok = this.advance();
      const name = this.expect('ident', 'expected a loop variable name');
      this.expect('in', "expected 'in' after loop variable");
      const from = this.expression();
      this.expect('..', "expected '..' in range loop");
      const to = this.expression();
      this.expect(')', "expected ')' after range");
      const body = this.body();
      return { kind: 'ForRange', name: name.value, nameStart: name.start, nameEnd: name.end, varStart: varTok.start, from, to, body, start: kw.start, end: this.prev.end };
    }
    let init;
    if (this.check('var') || this.check('let')) init = this.declaration();
    else init = this.simpleStatement(true);
    const cond = this.expression();
    this.expectSemicolon("expected ';' after loop condition");
    const step = this.simpleStatement(false);
    this.expect(')', "expected ')' after for clauses");
    const body = this.body();
    return { kind: 'For', init, cond, step, body, start: kw.start, end: this.prev.end };
  }

  // ---- expressions ----
  expression() { return this.binary(0); }

  binary(level) {
    if (level === LEVELS.length) return this.cast();
    let left = this.binary(level + 1);
    if (level === 0) {
      if (this.check('?')) {
        const q = this.advance();
        const a = this.binary(1);
        this.expect(':', "expected ':' after '?' in ternary expression");
        const b = this.binary(0);
        left = { kind: 'Ternary', cond: left, then: a, else: b, opStart: q.start, start: left.start, end: b.end };
      }
    } else {
      while (LEVELS[level].includes(this.cur.type)) {
        const op = this.advance();
        const right = this.binary(level + 1);
        left = { kind: 'Binary', op: op.value, opStart: op.start, opEnd: op.end, left, right, start: left.start, end: right.end };
      }
    }
    return left;
  }

  cast() {
    let e = this.unary();
    while (this.check('as')) {
      const as = this.advance();
      const type = this.parseType(false);
      e = { kind: 'Cast', expr: e, type, asStart: as.start, start: e.start, end: type.end };
    }
    return e;
  }

  unary() {
    if (++this.depth > MAX_DEPTH) this.fail(this.cur, 'expression is nested too deeply');
    let r;
    if (this.check('-') || this.check('not')) {
      const op = this.advance();
      const operand = this.unary();
      r = { kind: 'Unary', op: op.value, opStart: op.start, operand, start: op.start, end: operand.end };
    } else r = this.postfix();
    this.depth--;
    return r;
  }

  isGenericCallAhead() {
    let i = 1;
    const t = this.toks[this.pos + i];
    if (!t || !(TYPE_TOKENS.has(t.type) || t.type === 'ident')) return false;
    i++;
    while (this.checkAhead(i, '[') && this.checkAhead(i + 1, ']')) i += 2;
    return this.checkAhead(i, '>') && this.checkAhead(i + 1, '(');
  }

  postfix() {
    let e = this.primary();
    for (;;) {
      let typeArgs = [];
      if (this.check('<') && e.kind === 'Ident' && this.isGenericCallAhead()) {
        this.advance();
        typeArgs.push(this.parseType(false));
        this.expect('>', "expected '>' after type argument");
      }
      if (this.check('(')) {
        const open = this.advance();
        const args = [];
        if (!this.check(')')) {
          do { args.push(this.expression()); } while (this.match(','));
        }
        this.expect(')', "expected ')' after arguments");
        e = { kind: 'Call', callee: e, args, typeArgs, openStart: open.start, start: e.start, end: this.prev.end };
      } else if (this.check('[')) {
        this.advance();
        const index = this.expression();
        this.expect(']', "expected ']' after index");
        e = { kind: 'Index', object: e, index, start: e.start, end: this.prev.end };
      } else if (this.check('.')) {
        const dot = this.advance();
        const m = this.cur.type === 'ident' ? this.advance() : null;
        if (!m) return this.fail(this.cur, "expected a member name after '.'");
        e = { kind: 'Member', object: e, name: m.value, nameStart: m.start, nameEnd: m.end, dotStart: dot.start, start: e.start, end: m.end };
      } else if (this.check('?.')) {
        const dot = this.advance();
        const m = this.cur.type === 'ident' ? this.advance() : null;
        if (!m) return this.fail(this.cur, "expected a member name after '?.'");
        e = { kind: 'SafeMember', object: e, name: m.value, nameStart: m.start, nameEnd: m.end, dotStart: dot.start, start: e.start, end: m.end };
      } else if (this.check('{') && namedInitHead(e)) {
        // Named struct/class initializer: Name { field: value, ... }
        e = this.parseNamedInit(e);
      } else break;
    }
    return e;
  }

  primary() {
    const t = this.cur;
    switch (t.type) {
      case 'int': this.advance(); return { kind: 'Int', value: t.value, start: t.start, end: t.end };
      case 'float': this.advance(); return { kind: 'Float', value: t.value, start: t.start, end: t.end };
      case 'true': case 'false': this.advance(); return { kind: 'Bool', value: t.type === 'true', start: t.start, end: t.end };
      case 'null': this.advance(); return { kind: 'Null', start: t.start, end: t.end };
      case 'string': this.advance(); return { kind: 'String', value: unescape(t.value.slice(1, -1)), start: t.start, end: t.end };
      case 'strstart': return this.interpolated();
      case 'self': this.advance(); return { kind: 'Self', name: 'self', start: t.start, end: t.end };
      case 'ident': this.advance(); return { kind: 'Ident', name: t.value, start: t.start, end: t.end };
      case '(': {
        this.advance();
        if (++this.depth > MAX_DEPTH) this.fail(t, 'expression is nested too deeply');
        const inner = this.expression();
        this.depth--;
        this.expect(')', "expected ')' after expression");
        return { kind: 'Paren', expr: inner, start: t.start, end: this.prev.end };
      }
      case '[': {
        this.advance();
        const elements = [];
        if (!this.check(']')) { do { elements.push(this.expression()); } while (this.match(',')); }
        this.expect(']', "expected ']' after array elements");
        return { kind: 'Array', elements, start: t.start, end: this.prev.end };
      }
      default:
        return this.fail(t, 'expected an expression');
    }
  }

  interpolated() {
    const start = this.advance();
    const parts = [{ start: start.start, end: start.end }];
    const exprs = [];
    for (;;) {
      exprs.push(this.expression());
      if (this.check('strmid')) { const m = this.advance(); parts.push({ start: m.start, end: m.end }); }
      else if (this.check('strend')) { const e = this.advance(); parts.push({ start: e.start, end: e.end }); break; }
      else this.fail(this.cur, "expected '}' to close interpolation");
    }
    return { kind: 'Interp', parts, exprs, start: start.start, end: this.prev.end };
  }

  /** Parse `Name { field: value, ... }`. The head identifier is already in `head`. */
  parseNamedInit(head) {
    const open = this.advance(); // {
    const fields = [];
    if (!this.check('}')) {
      do {
        const nameTok = this.expect('ident', "expected a field name in initializer");
        this.expect(':', "expected ':' after field name in initializer");
        const val = this.expression();
        fields.push({ name: nameTok.value, nameStart: nameTok.start, nameEnd: nameTok.end, value: val });
      } while (this.match(','));
      // tolerate a trailing comma by allowing '}' right after
    }
    this.expect('}', "expected '}' to close initializer");
    return { kind: 'NamedInit', head, fields, openStart: open.start, closeEnd: this.prev.end, start: head.start, end: this.prev.end };
  }
}

function isPlace(e) {
  if (e.kind === 'Paren') return false;
  return e.kind === 'Ident' || e.kind === 'Index' || e.kind === 'Member' || e.kind === 'SafeMember';
}

/** A named initializer `Name { ... }` is only valid when the head is a plain identifier that names a type (capitalized). */
function namedInitHead(e) {
  return e && e.kind === 'Ident' && /^[A-Z]/.test(e.name);
}

function unescape(s) {
  return s.replace(/\\(.)/g, (m, c) => ({ n: '\n', t: '\t', r: '\r', 0: '\0', '\\': '\\', '"': '"', $: '$' }[c] ?? m));
}

/** Parse source text. Returns tokens, comments, ast and every lexer/parser error (offset based). */
function parse(text) {
  const lex = tokenize(text);
  const p = new Parser(lex.tokens);
  const ast = p.parseProgram();
  // Like the compiler, one broken token usually makes the parser complain too: keep only the first
  // problem per line so the editor is not flooded.
  const lexLines = new Set();
  const { LineMap } = require('./lexer');
  const lm = new LineMap(text);
  for (const e of lex.errors) lexLines.add(lm.position(e.start).line);
  const parseErrors = p.errors.filter((e) => !lexLines.has(lm.position(e.start).line));
  return {
    text, lineMap: lm, tokens: lex.tokens, comments: lex.comments, ast,
    lexErrors: lex.errors, parseErrors,
  };
}

module.exports = { parse, Parser, unescape };
