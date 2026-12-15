'use strict';
const { tokenize } = require('../core/lexer');
/** Code lenses (Run / reference counts), inlay hints and semantic tokens. */
const vscode = require('vscode');

// ------------------------------------------------------------------ code lenses
class Lenses {
  constructor(service) {
    this.service = service;
    this.emitter = new vscode.EventEmitter();
    this.onDidChangeCodeLenses = this.emitter.event;
  }
  refresh() { this.emitter.fire(); }

  provideCodeLenses(doc) {
    const svc = this.service, cfg = svc.cfg();
    const an = svc.analysis(doc);
    const lenses = [];
    for (const sym of an.decls.order) {
      const line = an.lineMap.position(sym.nameStart).line;
      const range = new vscode.Range(line, 0, line, 0);
      const isMain = sym.kind === 'function' && sym.name === 'main';
      if (isMain && cfg.get('codeLens.run')) {
        lenses.push(new vscode.CodeLens(range, { title: '$(play) Run', command: 'bytevite.buildRun', arguments: [doc.uri] }));
        lenses.push(new vscode.CodeLens(range, { title: '$(tools) Build', command: 'bytevite.build', arguments: [doc.uri] }));
        lenses.push(new vscode.CodeLens(range, { title: '$(file-code) Emit IR', command: 'bytevite.emitIr', arguments: [doc.uri] }));
      }
      if (!isMain && cfg.get('codeLens.references') && sym.kind !== 'variable') {
        const lens = new vscode.CodeLens(range);
        lens.$data = { uri: doc.uri, sym, file: doc.uri.fsPath };
        lenses.push(lens);
      }
    }
    return lenses;
  }

  resolveCodeLens(lens) {
    const d = lens.$data;
    if (!d) return lens;
    const svc = this.service;
    const found = [];
    for (const [file, { an, uses }] of svc.usesEverywhere(d.sym, d.file)) {
      for (const u of uses) if (u.access !== 'decl') found.push(svc.location(an, file, u.start, u.end));
    }
    const n = found.length;
    lens.command = {
      title: n === 1 ? '1 reference' : `${n} references`,
      command: 'bytevite.showReferences',
      arguments: [d.uri, lens.range.start, found],
    };
    return lens;
  }
}

// ------------------------------------------------------------------ inlay hints
class Hints {
  constructor(service) { this.service = service; }

  provideInlayHints(doc, range) {
    const svc = this.service, cfg = svc.cfg();
    const an = svc.analysis(doc);
    const lo = doc.offsetAt(range.start), hi = doc.offsetAt(range.end);
    const out = [];
    const at = (offset) => { const p = an.lineMap.position(offset); return new vscode.Position(p.line, p.character); };

    if (cfg.get('inlayHints.types')) {
      for (const s of an.symbols) {
        if (s.kind !== 'variable' || !s.isLocal || !s.inferred || !s.type || s.isLoopVar) continue;
        if (s.nameEnd < lo || s.nameEnd > hi) continue;
        const h = new vscode.InlayHint(at(s.nameEnd), `: ${s.type}`, vscode.InlayHintKind.Type);
        h.paddingLeft = false;
        out.push(h);
      }
    }
    if (cfg.get('inlayHints.parameterNames')) {
      for (const c of an.calls) {
        const args = c.node.args;
        if (!args || !args.length) continue;
        let params = null;
        if (c.resolved) params = c.resolved.params;
        else if (c.ctor) params = c.ctor.kind === 'struct' ? c.ctor.fields : (c.ctor.inits[0] ? c.ctor.inits[0].params : null);
        else if (c.cands && c.cands.length === 1) params = c.cands[0].params;
        if (!params) continue;
        args.forEach((a, i) => {
          const p = params[i];
          if (!p || a.start < lo || a.start > hi) return;
          if (a.kind === 'Ident' && a.name === p.name) return;
          const h = new vscode.InlayHint(at(a.start), `${p.name}:`, vscode.InlayHintKind.Parameter);
          h.paddingRight = true;
          out.push(h);
        });
      }
    }
    return out;
  }
}

// ------------------------------------------------------------------ semantic tokens
const TYPES = ['namespace', 'struct', 'class', 'function', 'method', 'parameter', 'property', 'variable',
  'declKeyword', 'controlKeyword', 'importKeyword', 'logicalKeyword', 'castKeyword', 'selfKeyword'];

/** Keyword token -> semantic token type, so each family of keywords (and `self`) gets its own color. */
const KEYWORD_KIND = {
  let: 'declKeyword', var: 'declKeyword', fn: 'declKeyword', struct: 'declKeyword', class: 'declKeyword', native: 'declKeyword', operator: 'declKeyword', private: 'declKeyword',
  if: 'controlKeyword', else: 'controlKeyword', for: 'controlKeyword', while: 'controlKeyword', in: 'controlKeyword', break: 'controlKeyword', continue: 'controlKeyword', return: 'controlKeyword',
  import: 'importKeyword', and: 'logicalKeyword', or: 'logicalKeyword', not: 'logicalKeyword', as: 'castKeyword', self: 'selfKeyword',
};
const MODS = ['declaration', 'readonly'];
const LEGEND = new vscode.SemanticTokensLegend(TYPES, MODS);

function tokenKind(sym) {
  switch (sym.kind) {
    case 'function': return 'function';
    case 'method': case 'constructor': return 'method';
    case 'class': case 'native-class': return 'class';
    case 'struct': return 'struct';
    case 'field': return 'property';
    case 'parameter': return 'parameter';
    case 'variable': return 'variable';
    case 'constant': return 'variable';
    case 'namespace': return 'namespace';
    default: return null;
  }
}

class Semantic {
  constructor(service) { this.service = service; }

  provideDocumentSemanticTokens(doc) {
    const svc = this.service;
    const an = svc.analysis(doc);
    const marks = new Map();
    const add = (start, end, sym, decl) => {
      const kind = tokenKind(sym);
      if (!kind || end <= start) return;
      let mods = decl ? 1 : 0;
      if ((sym.kind === 'variable' || sym.kind === 'field') && (sym.mutable === false || sym.isVar === false)) mods |= 2;
      if (sym.kind === 'constant') mods |= 2;
      marks.set(start, { start, end, type: TYPES.indexOf(kind), mods });
    };
    for (const d of svc.declSites(an)) add(d.start, d.end, d.sym, true);
    for (const r of an.refs) if (r.sym) add(r.start, r.end, r.sym, r.access === 'decl');
    for (const t of tokenize(doc.getText()).tokens) {
      const kind = KEYWORD_KIND[t.type];
      if (kind && t.type === t.value) marks.set(t.start, { start: t.start, end: t.end, type: TYPES.indexOf(kind), mods: 0 });
    }
    const builder = new vscode.SemanticTokensBuilder(LEGEND);
    for (const m of [...marks.values()].sort((a, b) => a.start - b.start)) {
      const p = an.lineMap.position(m.start);
      if (an.lineMap.position(m.end).line !== p.line) continue;
      builder.push(p.line, p.character, m.end - m.start, m.type, m.mods);
    }
    return builder.build();
  }
}

function register(ctx, service) {
  const sel = { language: 'bytevite' };
  const lenses = new Lenses(service);
  ctx.subscriptions.push(
    vscode.languages.registerCodeLensProvider(sel, lenses),
    vscode.languages.registerInlayHintsProvider(sel, new Hints(service)),
    vscode.languages.registerDocumentSemanticTokensProvider(sel, new Semantic(service), LEGEND),
  );
  return { lenses };
}

module.exports = { register, Lenses, Hints, Semantic, LEGEND };
