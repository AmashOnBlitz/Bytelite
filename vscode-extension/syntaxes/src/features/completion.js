'use strict';
const vscode = require('vscode');
const path = require('path');
const fs = require('fs');
const { stringState, chainBefore, resolveChain, contextAt } = require('../core/typing');
const { LIBRARIES, LIBRARY_NAMES, ARRAY_METHODS } = require('../core/stdlib');
const { KEYWORDS, TYPES } = require('../core/docs');
const { librarySymbols, isArrayType, elemType, isNullable, unwrapNullable } = require('../core/symbols');
const { describeSymbol, callSnippet, fnDecl, paramList } = require('./describe');

const K = vscode.CompletionItemKind;
const RETRIGGER_PARAMS = { command: 'editor.action.triggerParameterHints', title: 'Signature help' };

function md(text) { const m = new vscode.MarkdownString(text); return m; }

class CompletionProvider {
  constructor(service) { this.service = service; }

  async provideCompletionItems(doc, position) {
    const svc = this.service;
    const an = svc.analysis(doc);
    const text = doc.getText();
    const offset = doc.offsetAt(position);
    const line = doc.lineAt(position.line).text;
    const prefix = line.slice(0, position.character);
    const lineStart = offset - position.character;

    // ---- import "…" : libraries and files ----
    const imp = /^\s*import\s+"([^"]*)$/.exec(prefix);
    if (imp) return this.importPathItems(doc, an, position, line, imp[1]);
    const impBare = /^\s*import\s+([A-Za-z_]*)$/.exec(prefix);
    if (impBare) return this.importBareItems(doc, an, position, impBare[1]);

    const st = stringState(prefix);
    if (st === 'comment' || st === 'string') return [];

    // ---- named initializer field position: Name { field: ... , field: <here> } ----
    const namedField = this.detectNamedInitFieldPosition(text, offset, prefix);
    if (namedField) return this.namedInitFieldItems(an, namedField, offset);

    // ---- null-safe member access `?.` ----
    const safeDot = /(\?\.)\s*([A-Za-z_]\w*)?$/.exec(prefix);
    if (safeDot) {
      const dotAt = safeDot.index;
      const chain = chainBefore(text, lineStart + dotAt);
      const res = resolveChain(an, offset, chain);
      return res ? this.memberItems(an, res, offset, /*safe*/true) : [];
    }

    // ---- member access `.` ----
    const dot = /(\.)\s*([A-Za-z_]\w*)?$/.exec(prefix);
    if (dot) {
      const dotAt = dot.index;
      if (prefix[dotAt - 1] === '.' || /\d/.test(prefix[dotAt - 1] || '') && !/[A-Za-z_]\d*$/.test(prefix.slice(0, dotAt))) return [];
      const chain = chainBefore(text, lineStart + dotAt);
      const res = resolveChain(an, offset, chain);
      // If the receiver is nullable and we used `.`, suggest `?.` members as a hint.
      if (res && res.type && isNullable(res.type)) {
        const items = this.memberItems(an, { ...res, type: unwrapNullable(res.type) }, offset);
        // Tag every item so a quick accept still works, but the detail says "use ?.".
        for (const it of items) it.detail = (it.detail || '') + '  (use ?.)';
        return items;
      }
      return res ? this.memberItems(an, res, offset) : [];
    }

    // ---- type position ----
    const typePos = /(?::\s*|->\s*|\bas\s+)([A-Za-z_]\w*\??)$/.exec(prefix);
    if (typePos) {
      const stmt = prefix.slice(Math.max(prefix.lastIndexOf(';'), prefix.lastIndexOf('{'), prefix.lastIndexOf('(')) + 1);
      const isTernary = /:\s*([A-Za-z_]\w*\??)$/.test(prefix) && stmt.includes('?') && !/->/.test(stmt);
      if (!isTernary) return this.typeItems(an, { allowVoid: /->\s*[A-Za-z_]*$/.test(prefix), offset });
    }

    // ---- general ----
    return this.generalItems(doc, an, offset, prefix);
  }

  // ------------------------------------------------------------------ imports
  importInsertEdit(doc, an, lib) {
    const last = [...an.decls.imports].pop();
    const line = `import "${lib}";`;
    if (last) {
      const p = an.lineMap.position(last.end);
      return vscode.TextEdit.insert(new vscode.Position(p.line, an.lineMap.lineEnd(p.line)), `\n${line}`);
    }
    return vscode.TextEdit.insert(new vscode.Position(0, 0), `${line}\n\n`);
  }

  bytFilesNear(doc, an) {
    const out = [];
    const here = path.dirname(doc.uri.fsPath);
    const seen = new Set([doc.uri.fsPath]);
    const add = (file, origin) => {
      if (seen.has(file)) return;
      seen.add(file);
      const base = origin === 'install' ? this.service.installDir() : here;
      const rel = path.relative(base, file).split(path.sep).join('/');
      out.push({ rel, file, origin });
    };
    const scan = (dir, depth, origin) => {
      let entries = [];
      try { entries = fs.readdirSync(dir, { withFileTypes: true }); } catch { return; }
      for (const e of entries) {
        if (e.name.startsWith('.') || e.name === 'node_modules' || e.name === 'out' || e.name === 'build') continue;
        const full = path.join(dir, e.name);
        if (e.isDirectory() && depth > 0) scan(full, depth - 1, origin);
        else if (e.isFile() && e.name.endsWith('.byt')) add(full, origin);
      }
    };
    scan(here, 2, 'local');
    const inst = this.service.installDir();
    if (inst) scan(inst, 2, 'install');
    return out;
  }

  async importPathItems(doc, an, position, line, typed) {
    const items = [];
    const startCol = position.character - typed.length;
    const closeQuote = line.indexOf('"', position.character);
    const range = new vscode.Range(position.line, startCol, position.line, closeQuote >= 0 ? closeQuote : position.character);
    const already = new Set(an.imports.map((i) => i.path));
    for (const name of LIBRARY_NAMES) {
      if (name === 'prelude') continue;
      const lib = LIBRARIES[name];
      const it = new vscode.CompletionItem({ label: name, description: 'standard library' }, K.Module);
      it.detail = `import "${name}";`;
      it.documentation = md(`${lib.doc}\n\n**${lib.functions.length}** functions, **${lib.constants.length}** constants`);
      it.range = range; it.insertText = name; it.filterText = name;
      it.sortText = (already.has(name) ? '9' : '0') + name;
      if (already.has(name)) it.tags = [vscode.CompletionItemTag.Deprecated], it.detail += ' (already imported)';
      items.push(it);
    }
    for (const f of this.bytFilesNear(doc, an)) {
      const it = new vscode.CompletionItem({ label: f.rel, description: f.origin === 'install' ? 'install dir' : 'file' }, K.File);
      it.detail = f.origin === 'install' ? 'ByteLite install directory' : 'ByteLite file in your project';
      it.documentation = md(`\`${f.file}\``);
      it.range = range; it.insertText = f.rel; it.filterText = f.rel;
      it.sortText = (already.has(f.rel) ? '9' : '1') + f.rel;
      items.push(it);
    }
    return new vscode.CompletionList(items, false);
  }

  importBareItems(doc, an, position, typed) {
    const range = new vscode.Range(position.line, position.character - typed.length, position.line, position.character);
    const items = [];
    for (const name of LIBRARY_NAMES) {
      if (name === 'prelude') continue;
      const it = new vscode.CompletionItem({ label: `"${name}"`, description: 'standard library' }, K.Module);
      it.range = range; it.insertText = `"${name}";`; it.filterText = `"${name}"`; it.documentation = md(LIBRARIES[name].doc);
      it.sortText = '0' + name; items.push(it);
    }
    for (const f of this.bytFilesNear(doc, an)) {
      const it = new vscode.CompletionItem({ label: `"${f.rel}"`, description: 'file' }, K.File);
      it.range = range; it.insertText = `"${f.rel}";`; it.filterText = `"${f.rel}"`; it.sortText = '1' + f.rel; items.push(it);
    }
    return items;
  }

  // ------------------------------------------------------------------ members
  groupByName(list) {
    const m = new Map();
    for (const f of list) { if (!m.has(f.name)) m.set(f.name, []); m.get(f.name).push(f); }
    return m;
  }

  fnItem(sym, cands, sortPrefix = '2') {
    const it = new vscode.CompletionItem(sym.name, sym.kind === 'method' ? K.Method : K.Function);
    const shown = cands.length > 1 ? cands.reduce((a, b) => (b.params.length < a.params.length ? b : a), cands[0]) : cands[0];
    it.detail = fnDecl(shown).replace(/^native /, '') + (cands.length > 1 ? `   (+${cands.length - 1} overload${cands.length > 2 ? 's' : ''})` : '');
    it.documentation = describeSymbol(shown, { cands });
    it.insertText = callSnippet(sym.name, shown.params);
    if (shown.params.length) it.command = RETRIGGER_PARAMS;
    it.sortText = sortPrefix + sym.name;
    return it;
  }

  memberItems(an, res, offset) {
    const items = [];
    const ctx = contextAt(an.parsed.tokens, offset);
    if (res.ns) {
      const ns = res.ns;
      if (ns.kind === 'library') {
        for (const [name, list] of this.groupByName([...ns.lib.functions.values()].flat())) items.push(this.fnItem(list[0], list, '1'));
        for (const c of ns.lib.constants.values()) {
          const it = new vscode.CompletionItem(c.name, K.Constant);
          it.detail = `${ns.name}.${c.name}: Float = ${c.value}`; it.documentation = describeSymbol(c); it.sortText = '0' + c.name; items.push(it);
        }
        for (const t of ns.lib.classes.values()) {
          const it = new vscode.CompletionItem(t.name, K.Class); it.detail = `class ${t.name}`; it.documentation = describeSymbol(t);
          it.insertText = new vscode.SnippetString(`${t.name}($1)`); it.sortText = '2' + t.name; items.push(it);
        }
      } else {
        for (const [, list] of this.groupByName([...ns.decls.functions.values()].flat())) items.push(this.fnItem(list[0], list, '1'));
        for (const g of ns.decls.globals.values()) { const it = new vscode.CompletionItem(g.name, K.Variable); it.detail = `${g.mutable ? 'var' : 'let'} ${g.name}: ${g.type || '?'}`; it.documentation = describeSymbol(g); items.push(it); }
        for (const t of ns.decls.types.values()) { const it = new vscode.CompletionItem(t.name, t.kind === 'struct' ? K.Struct : K.Class); it.documentation = describeSymbol(t); items.push(it); }
      }
      return items;
    }
    const type = res.type;
    if (!type) return items;
    if (isArrayType(type)) {
      const et = elemType(type);
      const len = new vscode.CompletionItem('length', K.Property);
      len.detail = 'Int — number of elements'; len.sortText = '0length'; items.push(len);
      for (const m of ARRAY_METHODS) {
        if (m.name === 'length') continue;
        const it = new vscode.CompletionItem(m.name, K.Method);
        const ps = m.params.map((p) => ({ name: p.name, type: p.type === 'T' ? et : p.type === 'T[]' ? et + '[]' : p.type }));
        it.detail = `${m.name}(${paramList(ps)}) -> ${m.sig.split('->')[1].trim().replace(/T/g, et)}`;
        it.documentation = md(m.doc);
        it.insertText = callSnippet(m.name, ps); if (ps.length) it.command = RETRIGGER_PARAMS;
        it.sortText = '1' + m.name; items.push(it);
      }
      return items;
    }
    const t = an.env.types.get(type);
    if (!t) return items;
    const inside = ctx.typeName === t.name;
    for (const f of t.fields) {
      if (f.isPrivate && !inside) continue;
      const it = new vscode.CompletionItem(f.name, K.Field);
      it.detail = `${f.isVar ? 'var' : 'let'} ${f.name}: ${f.type}`; it.documentation = describeSymbol(f); it.sortText = '0' + f.name; items.push(it);
    }
    for (const [, list] of this.groupByName([...t.methods.values()].flat())) {
      const visible = list.filter((m) => !m.isPrivate || inside);
      if (visible.length) items.push(this.fnItem(visible[0], visible, '1'));
    }
    return items;
  }

  // ------------------------------------------------------------------ types
  typeItems(an, { allowVoid }) {
    const items = [];
    for (const name of ['Int', 'Float', 'Bool', 'String']) {
      const it = new vscode.CompletionItem(name, K.Struct);
      it.detail = 'built-in type'; it.documentation = md(TYPES[name].doc); it.sortText = '0' + name; items.push(it);
      // Offer the nullable variant `T?` too.
      const nit = new vscode.CompletionItem(name + '?', K.Struct);
      nit.detail = `nullable ${name}`; nit.documentation = md(`A \`${name}\` that can also be \`null\`. Use \`?.\` and \`??\` to work with it.`); nit.sortText = '0' + name + '?'; items.push(nit);
    }
    if (allowVoid) { const v = new vscode.CompletionItem('Void', K.Struct); v.detail = 'no value'; v.documentation = md(TYPES.Void.doc); v.sortText = '0Void'; items.push(v); }
    for (const t of an.env.types.values()) {
      const it = new vscode.CompletionItem(t.name, t.kind === 'struct' ? K.Struct : K.Class);
      it.detail = `${t.kind === 'struct' ? 'struct' : 'class'} ${t.name}`; it.documentation = describeSymbol(t); it.sortText = '1' + t.name; items.push(it);
      // Nullable variant for user types too.
      const nit = new vscode.CompletionItem(t.name + '?', K.Struct);
      nit.detail = `nullable ${t.kind} ${t.name}`; nit.documentation = md(`A \`${t.name}\` (or \`null\`). Use \`?.\` and \`??\` to work with it.`); nit.sortText = '1' + t.name + '?'; items.push(nit);
    }
    return items;
  }

  // ------------------------------------------------------------------ named-init field completion
  /** Walk backwards from `offset` looking for `Name {` that hasn't been closed yet. */
  detectNamedInitFieldPosition(text, offset, prefix) {
    // The cursor is on a field name only when the previous non-space char is `{` or `,`.
    const stripped = prefix.replace(/\s+$/, '');
    const last = stripped[stripped.length - 1];
    if (last !== '{' && last !== ',') return null;
    // Now scan back to the matching `{` to find the type name.
    let depth = 1, i = offset - 1;
    // Skip past the just-typed `{` or `,`.
    while (i >= 0 && /\s/.test(text[i])) i--;
    if (text[i] !== '{' && text[i] !== ',') return null;
    if (text[i] === ',') {
      // Walk back over an arbitrary number of `field: value` pairs to the `{`.
      i--;
      while (i >= 0) {
        while (i >= 0 && /\s/.test(text[i])) i--;
        if (text[i] !== '{') { /* skip */ }
        // Find the matching `{` at depth 0.
        let d = 0;
        for (; i >= 0; i--) {
          if (text[i] === '}') d++;
          else if (text[i] === '{') { if (d === 0) break; d--; }
        }
        if (i < 0) return null;
        break;
      }
    }
    // `i` now points at the `{`. The type name should be just before it.
    const braceAt = i;
    let j = braceAt - 1;
    while (j >= 0 && /\s/.test(text[j])) j--;
    let end = j + 1;
    while (j >= 0 && /[A-Za-z0-9_]/.test(text[j])) j--;
    const start = j + 1;
    if (end - start <= 0) return null;
    const name = text.slice(start, end);
    if (!/^[A-Z]/.test(name)) return null;
    // Collect names already supplied.
    const body = text.slice(braceAt + 1, offset);
    const used = new Set();
    const re = /([A-Za-z_]\w*)\s*:/g;
    let m;
    while ((m = re.exec(body))) used.add(m[1]);
    return { typeName: name, used };
  }

  /** Completion items for fields of a struct/class that haven't been named yet in this initializer. */
  namedInitFieldItems(an, info, offset) {
    const type = an.env.types.get(info.typeName);
    if (!type) return [];
    const items = [];
    for (const f of type.fields) {
      if (info.used.has(f.name)) continue;
      const it = new vscode.CompletionItem(f.name, K.Field);
      it.detail = `${f.isVar ? 'var' : 'let'} ${f.name}: ${f.type}`;
      it.documentation = describeSymbol(f);
      // Insert as `name: $1` so the cursor lands on the value.
      it.insertText = new vscode.SnippetString(`${f.name}: \${1:value}`);
      it.sortText = '0' + f.name;
      items.push(it);
    }
    return items;
  }

  // ------------------------------------------------------------------ general
  generalItems(doc, an, offset) {
    const items = [];
    const seen = new Set();
    const push = (it, key) => { const k = key || it.label; if (seen.has(k)) return; seen.add(k); items.push(it); };
    const ctx = contextAt(an.parsed.tokens, offset);
    const autoImport = this.service.cfg().get('completion.autoImport');

    // keywords
    const topKw = ['fn', 'struct', 'class', 'import', 'let', 'var', 'native'];
    const typeKw = ['var', 'let', 'fn', 'private'];
    const stmtKw = ['let', 'var', 'if', 'else', 'for', 'while', 'return', 'break', 'continue', 'true', 'false', 'null', 'and', 'or', 'not', 'as'];
    const kws = ctx.kind === 'top' ? topKw : ctx.kind === 'type' ? typeKw : stmtKw;
    const templates = {
      if: 'if (${1:condition}) {\n\t$0\n}', while: 'while (${1:condition}) {\n\t$0\n}',
      for: 'for (var ${1:i} in ${2:0}..${3:10}) {\n\t$0\n}', fn: 'fn ${1:name}(${2}) -> ${3:Void} {\n\t$0\n}',
      class: 'class ${1:Name} {\n\t$0\n}', struct: 'struct ${1:Name} {\n\t$0\n}', import: 'import "${1:math}";',
      return: 'return $0;',
    };
    for (const k of kws) {
      const d = KEYWORDS[k];
      const it = new vscode.CompletionItem(k, K.Keyword);
      it.detail = d ? d.detail : 'keyword';
      it.documentation = d ? md(`${d.doc}${d.example ? '\n\n```bytelite\n' + d.example + '\n```' : ''}`) : undefined;
      if (templates[k]) it.insertText = new vscode.SnippetString(templates[k]);
      it.sortText = '6' + k;
      push(it, 'kw:' + k);
    }
    if (ctx.kind === 'top' || ctx.kind === 'type') return items;

    // self
    const locals = an.visibleLocals(offset);
    if (locals.has('self')) {
      const it = new vscode.CompletionItem('self', K.Keyword); it.detail = locals.get('self').type; it.sortText = '0self';
      it.documentation = md(KEYWORDS.self.doc); push(it, 'self');
    }
    // locals & parameters
    for (const [name, v] of locals) {
      if (name === 'self') continue;
      const it = new vscode.CompletionItem(name, K.Variable);
      it.detail = v.kind === 'parameter' ? `(parameter) ${name}: ${v.type || '?'}` : `${v.mutable ? 'var' : 'let'} ${name}: ${v.type || '?'}`;
      it.documentation = describeSymbol(v); it.sortText = '0' + name; push(it, 'v:' + name);
    }
    // globals
    for (const g of an.env.globals.values()) {
      const it = new vscode.CompletionItem(g.name, K.Variable);
      it.detail = `(global) ${g.mutable ? 'var' : 'let'} ${g.name}: ${g.type || '?'}`; it.documentation = describeSymbol(g); it.sortText = '1' + g.name; push(it, 'v:' + g.name);
    }
    // functions
    for (const [name, list] of this.groupByName([...an.env.functions.values()].flat().filter((f) => !f.isOperator && !f.name.startsWith('operator')))) {
      const own = list.find((f) => !f.builtin);
      const it = this.fnItem(list[0], list, own ? '2' : '3');
      if (!own) it.detail += `   [${list[0].library}]`;
      push(it, 'f:' + name);
    }
    // library constants (already imported)
    for (const c of an.env.constants.values()) {
      const it = new vscode.CompletionItem(c.name, K.Constant);
      it.detail = `${c.library}.${c.name}: Float = ${c.value}`; it.documentation = describeSymbol(c); it.sortText = '3' + c.name; push(it, 'c:' + c.name);
    }
    // types (constructors)
    for (const t of an.env.types.values()) {
      const it = new vscode.CompletionItem(t.name, t.kind === 'struct' ? K.Struct : K.Class);
      const init = t.kind === 'struct' ? { params: t.fields.map((f) => ({ name: f.name, type: f.type })) } : (t.inits[0] || { params: [] });
      it.detail = `${t.kind === 'struct' ? 'struct' : 'class'} ${t.name}`; it.documentation = describeSymbol(t);
      it.insertText = callSnippet(t.name, init.params); if (init.params.length) it.command = RETRIGGER_PARAMS;
      it.sortText = '4' + t.name; push(it, 't:' + t.name);
    }
    for (const name of ['Int', 'Float', 'Bool', 'String']) {
      const it = new vscode.CompletionItem(name, K.Struct); it.detail = 'built-in type'; it.documentation = md(TYPES[name].doc); it.sortText = '5' + name; push(it, 't:' + name);
    }
    // namespaces already imported
    for (const [name, ns] of an.env.namespaces) {
      if (name === 'prelude') continue;
      const it = new vscode.CompletionItem(name, K.Module);
      it.detail = ns.kind === 'library' ? 'standard library' : 'module';
      it.documentation = md(ns.kind === 'library' ? LIBRARIES[name].doc : `Imported file \`${name}.byt\``);
      it.insertText = name; it.sortText = '4' + name; push(it, 'ns:' + name);
    }

    // auto-import candidates
    if (autoImport) {
      for (const libName of LIBRARY_NAMES) {
        if (an.env.libs.has(libName)) continue;
        const ls = librarySymbols(libName);
        const edit = this.importInsertEdit(doc, an, libName);
        const addAuto = (it, key) => { if (seen.has(key)) return; it.additionalTextEdits = [edit]; it.sortText = '9' + it.label; it.detail = `${it.detail || ''}  — auto-import "${libName}"`; push(it, key); };
        for (const [name, list] of ls.functions) { const it = this.fnItem(list[0], list, '9'); addAuto(it, 'f:' + name); }
        for (const c of ls.constants.values()) { const it = new vscode.CompletionItem(c.name, K.Constant); it.detail = `${libName}.${c.name}`; it.documentation = describeSymbol(c); addAuto(it, 'c:' + c.name); }
        for (const t of ls.classes.values()) { const it = new vscode.CompletionItem(t.name, K.Class); it.detail = `class ${t.name}`; it.documentation = describeSymbol(t); it.insertText = new vscode.SnippetString(`${t.name}($1)`); addAuto(it, 't:' + t.name); }
        const nsIt = new vscode.CompletionItem(libName, K.Module); nsIt.detail = 'standard library'; nsIt.documentation = md(LIBRARIES[libName].doc);
        addAuto(nsIt, 'ns:' + libName);
      }
    }
    return items;
  }
}

function register(ctx, service) {
  const sel = { language: 'bytelite' };
  ctx.subscriptions.push(vscode.languages.registerCompletionItemProvider(sel, new CompletionProvider(service), '.', '?', '"', '/', ':', ' '));
}

module.exports = { register, CompletionProvider };
