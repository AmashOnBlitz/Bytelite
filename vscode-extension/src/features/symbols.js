'use strict';
/** Outline, workspace symbols, folding ranges and clickable import paths. */
const vscode = require('vscode');
const { sigText } = require('../core/symbols');

const SK = vscode.SymbolKind;

/** Outline entries for one analysis, as plain data (the providers below turn them into vscode objects). */
function outline(an) {
  const items = [];
  for (const imp of an.decls.imports) items.push({ name: `import "${imp.path}"`, kind: SK.Module, start: imp.start, end: imp.end, nameStart: imp.pathStart, nameEnd: imp.pathEnd, detail: '', children: [] });
  for (const sym of an.decls.order) {
    if (sym.kind === 'function') items.push({ name: sym.name, kind: SK.Function, start: sym.start, end: sym.end, nameStart: sym.nameStart, nameEnd: sym.nameEnd, detail: sigText(sym), children: [] });
    else if (sym.kind === 'variable') items.push({ name: sym.name, kind: sym.mutable ? SK.Variable : SK.Constant, start: sym.start, end: sym.end, nameStart: sym.nameStart, nameEnd: sym.nameEnd, detail: sym.type || '', children: [] });
    else {
      const kids = [];
      for (const f of sym.fields) kids.push({ name: f.name, kind: SK.Field, start: f.start, end: f.end, nameStart: f.nameStart, nameEnd: f.nameEnd, detail: f.type || '', children: [] });
      for (const m of sym.inits) kids.push({ name: 'init', kind: SK.Constructor, start: m.start, end: m.end, nameStart: m.nameStart, nameEnd: m.nameEnd, detail: sigText(m), children: [] });
      for (const list of sym.methods.values()) for (const m of list) kids.push({ name: m.name, kind: SK.Method, start: m.start, end: m.end, nameStart: m.nameStart, nameEnd: m.nameEnd, detail: sigText(m), children: [] });
      kids.sort((a, b) => a.start - b.start);
      items.push({ name: sym.name, kind: sym.kind === 'struct' ? SK.Struct : SK.Class, start: sym.start, end: sym.end, nameStart: sym.nameStart, nameEnd: sym.nameEnd, detail: sym.kind, children: kids });
    }
  }
  return items;
}

class SymbolsProvider {
  constructor(service) { this.service = service; }

  provideDocumentSymbols(doc) {
    const an = this.service.analysis(doc);
    const svc = this.service;
    const make = (i) => {
      const s = new vscode.DocumentSymbol(i.name, i.detail, i.kind, svc.range(an, i.start, i.end), svc.range(an, i.nameStart, i.nameEnd));
      s.children = i.children.map(make);
      return s;
    };
    return outline(an).map(make);
  }

  provideWorkspaceSymbols(query) {
    const svc = this.service;
    const q = query.toLowerCase();
    const fuzzy = (name) => {
      if (!q) return true;
      let j = 0; const n = name.toLowerCase();
      for (let i = 0; i < n.length && j < q.length; i++) if (n[i] === q[j]) j++;
      return j === q.length;
    };
    const out = [];
    for (const file of svc.workspaceFiles()) {
      const an = svc.analysisFor(file);
      if (!an) continue;
      for (const i of outline(an)) {
        if (i.kind === SK.Module) continue;
        if (fuzzy(i.name)) out.push(new vscode.SymbolInformation(i.name, i.kind, '', svc.location(an, file, i.nameStart, i.nameEnd)));
        for (const k of i.children) if (fuzzy(k.name) && k.name !== 'init') out.push(new vscode.SymbolInformation(k.name, k.kind, i.name, svc.location(an, file, k.nameStart, k.nameEnd)));
      }
    }
    return out.slice(0, 300);
  }

  provideFoldingRanges(doc) {
    const an = this.service.analysis(doc);
    const lm = an.lineMap;
    const out = [];
    const stack = [];
    for (const t of an.parsed.tokens) {
      if (t.type === '{') stack.push(lm.position(t.start).line);
      else if (t.type === '}' && stack.length) {
        const s = stack.pop(), e = lm.position(t.start).line;
        if (e - 1 > s) out.push(new vscode.FoldingRange(s, e - 1));
      }
    }
    // multi-line block comments, and runs of `//` lines
    let run = null;
    for (const c of an.parsed.comments) {
      const a = lm.position(c.start).line, b = lm.position(c.end).line;
      if (c.kind === 'block') { if (b > a) out.push(new vscode.FoldingRange(a, b, vscode.FoldingRangeKind.Comment)); run = null; continue; }
      if (run && a === run.end + 1) run.end = a; else { if (run && run.end > run.start) out.push(new vscode.FoldingRange(run.start, run.end, vscode.FoldingRangeKind.Comment)); run = { start: a, end: a }; }
    }
    if (run && run.end > run.start) out.push(new vscode.FoldingRange(run.start, run.end, vscode.FoldingRangeKind.Comment));
    // a block of imports
    const imps = an.decls.imports.map((i) => lm.position(i.start).line);
    if (imps.length > 1 && imps[imps.length - 1] - imps[0] === imps.length - 1) out.push(new vscode.FoldingRange(imps[0], imps[imps.length - 1], vscode.FoldingRangeKind.Imports));
    return out;
  }

  provideDocumentLinks(doc) {
    const an = this.service.analysis(doc);
    const links = [];
    for (const imp of an.imports) {
      if (imp.kind !== 'module') continue;
      const link = new vscode.DocumentLink(this.service.range(an, imp.node.pathStart, imp.node.pathEnd), vscode.Uri.file(imp.resolved));
      link.tooltip = `Open ${imp.path}`;
      links.push(link);
    }
    return links;
  }
}

function register(ctx, service) {
  const sel = { language: 'Bytevite' };
  const p = new SymbolsProvider(service);
  ctx.subscriptions.push(
    vscode.languages.registerDocumentSymbolProvider(sel, p, { label: 'Bytevite' }),
    vscode.languages.registerWorkspaceSymbolProvider(p),
    vscode.languages.registerFoldingRangeProvider(sel, p),
    vscode.languages.registerDocumentLinkProvider(sel, p),
  );
}

module.exports = { register, SymbolsProvider, outline };
