'use strict';
const vscode = require('vscode');
const { KEYWORDS, TYPES, OPERATORS } = require('../core/docs');
const { LIBRARIES, ARRAY_METHODS } = require('../core/stdlib');
const { describeSymbol } = require('./describe');
const { isNullable, unwrapNullable } = require('../core/symbols');

class HoverProvider {
  constructor(service) { this.service = service; }

  provideHover(doc, position) {
    const svc = this.service;
    const an = svc.analysis(doc);
    const offset = doc.offsetAt(position);

    // import "…"
    for (const imp of an.imports) {
      const n = imp.node;
      if (n.pathStart <= offset && offset <= n.pathEnd) {
        const md = new vscode.MarkdownString();
        if (imp.kind === 'library') { md.appendCodeblock(`import "${imp.lib}";`, 'Bytevite'); md.appendMarkdown(LIBRARIES[imp.lib].doc); }
        else if (imp.kind === 'module') { md.appendCodeblock(`import "${imp.path}";`, 'Bytevite'); md.appendMarkdown(`\`${imp.resolved}\``); }
        else return null;
        return new vscode.Hover(md, svc.range(an, n.pathStart, n.pathEnd));
      }
    }

    // calls on arrays: `items.push(x)`
    for (const c of an.calls) {
      if (!c.arrayMethod) continue;
      const callee = c.node.callee;
      if (callee.nameStart <= offset && offset <= callee.nameEnd) {
        const method = ARRAY_METHODS.find((m) => m.name === c.name);
        return new vscode.Hover(describeSymbol({ kind: 'array-method', name: c.name, arrType: c.arrType, method }), svc.range(an, callee.nameStart, callee.nameEnd));
      }
    }

    const hit = svc.symbolAt(an, offset);
    if (hit) {
      const cands = hit.cands && hit.cands.length > 1 ? hit.cands : undefined;
      // If the variable is narrowed inside a null-checked branch, mention the narrowed type.
      const sym = hit.sym;
      if (sym && sym.isLocal && an.narrowed && an.narrowed.has(sym)) {
        const narrowed = an.narrowed.get(sym);
        const declared = sym.type || '?';
        if (narrowed && narrowed !== declared) {
          const md = new vscode.MarkdownString();
          md.appendCodeblock(`(narrowed) ${sym.mutable ? 'var' : 'let'} ${sym.name}: ${narrowed}`, 'Bytevite');
          md.appendMarkdown(`Inside this branch \`${sym.name}\` is treated as \`${narrowed}\` (declared as \`${declared}\`).`);
          return new vscode.Hover(md, svc.range(an, hit.start, hit.end));
        }
      }
      return new vscode.Hover(describeSymbol(sym, { cands }), svc.range(an, hit.start, hit.end));
    }

    // keywords, built-in types, operators
    const tok = an.parsed.tokens.find((t) => t.start <= offset && offset <= t.end && t.type !== 'eof');
    if (tok) {
      const d = KEYWORDS[tok.value] || TYPES[tok.value];
      if (d) {
        const md = new vscode.MarkdownString();
        md.appendMarkdown(`**${tok.value}** — ${d.detail || 'type'}\n\n${d.doc}`);
        if (d.example) md.appendCodeblock(d.example, 'Bytevite');
        return new vscode.Hover(md, svc.range(an, tok.start, tok.end));
      }
      const op = OPERATORS && OPERATORS[tok.value];
      if (op) return new vscode.Hover(new vscode.MarkdownString(`\`${tok.value}\` — ${op.doc || op}`), svc.range(an, tok.start, tok.end));
    }
    return null;
  }
}

function register(ctx, service) {
  ctx.subscriptions.push(vscode.languages.registerHoverProvider({ language: 'Bytevite' }, new HoverProvider(service)));
}

module.exports = { register, HoverProvider };
