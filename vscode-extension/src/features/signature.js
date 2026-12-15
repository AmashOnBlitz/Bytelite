'use strict';
const vscode = require('vscode');
const { chainBefore, resolveChain, enclosingCall, stringState } = require('../core/typing');
const { ARRAY_METHODS } = require('../core/stdlib');
const { isArrayType, elemType } = require('../core/symbols');
const { describeSymbol, paramList } = require('./describe');

const tail = (chain) => {
  const m = /([A-Za-z_]\w*)$/.exec(chain);
  if (!m) return null;
  const recv = chain.slice(0, m.index).replace(/\s*\.\s*$/, '');
  return { name: m[1], recv: recv || null };
};

/** All signatures a call like `recv.name(` could mean: [{ name, params, ret, sym, ctor }] */
function candidates(an, offset, chain) {
  const t = tail(chain);
  if (!t) return [];
  const fnSigs = (list) => list.map((f) => ({ name: f.name, params: f.params, ret: f.ret, sym: f, ctor: f.name === 'init' }));
  const typeSigs = (def) => {
    if (def.kind === 'struct') {
      // Partial init: every prefix of the field list is a valid argument count.
      // We expose the full list as the "primary" signature; signature help picks the matching
      // overload based on how many args the user has typed.
      return [{ name: def.name, params: def.fields.map((f) => ({ name: f.name, type: f.type })), ret: def.name, sym: def, ctor: true, partial: true }];
    }
    const inits = def.inits.length ? def.inits : [{ params: [] }];
    return inits.map((i) => ({ name: def.name, params: i.params, ret: def.name, sym: def, ctor: true }));
  };
  if (!t.recv) {
    const fns = an.env.functions.get(t.name);
    if (fns) return fnSigs(fns);
    const ty = an.env.types.get(t.name);
    return ty ? typeSigs(ty) : [];
  }
  const res = resolveChain(an, offset, t.recv);
  if (!res) return [];
  if (res.ns) {
    const ns = res.ns;
    if (ns.kind === 'library') {
      if (ns.lib.functions.has(t.name)) return fnSigs(ns.lib.functions.get(t.name));
      if (ns.lib.classes.has(t.name)) return typeSigs(ns.lib.classes.get(t.name));
    } else {
      if (ns.decls.functions.has(t.name)) return fnSigs(ns.decls.functions.get(t.name));
      if (ns.decls.types.has(t.name)) return typeSigs(ns.decls.types.get(t.name));
    }
    return [];
  }
  if (res.type && isArrayType(res.type)) {
    const et = elemType(res.type);
    const m = ARRAY_METHODS.find((x) => x.name === t.name);
    if (!m) return [];
    return [{
      name: m.name, doc: m.doc,
      params: m.params.map((p) => ({ name: p.name, type: p.type === 'T' ? et : p.type === 'T[]' ? et + '[]' : p.type })),
      ret: m.sig.split('->')[1].trim().replace(/\bT\b/g, et),
    }];
  }
  const def = res.type && an.env.types.get(res.type);
  if (def && def.methods.has(t.name)) return fnSigs(def.methods.get(t.name));
  return [];
}

class SignatureProvider {
  constructor(service) { this.service = service; }

  provideSignatureHelp(doc, position) {
    const an = this.service.analysis(doc);
    const text = doc.getText();
    const offset = doc.offsetAt(position);
    const linePrefix = doc.lineAt(position.line).text.slice(0, position.character);
    if (stringState(linePrefix) !== 'code') return null;
    const call = enclosingCall(text, offset);
    if (!call) return null;
    const chain = chainBefore(text, call.open);
    if (!chain || /^(if|while|for|return)$/.test(chain)) return null;
    const cands = candidates(an, offset, chain);
    if (!cands.length) return null;

    const help = new vscode.SignatureHelp();
    help.signatures = cands.map((c) => {
      const label = `${c.name}(${paramList(c.params)})${c.ctor ? '' : ' -> ' + c.ret}`;
      const si = new vscode.SignatureInformation(label, c.sym ? describeSymbol(c.sym) : new vscode.MarkdownString(c.doc || ''));
      si.parameters = c.params.map((p) => new vscode.ParameterInformation(`${p.name}: ${p.type}`));
      if (c.partial) si.documentation = new vscode.MarkdownString(`Struct initializer: pass any prefix of the fields (missing ones default to their type's zero value).`);
      return si;
    });
    const argc = call.argIndex + 1;
    // For partial struct init, every prefix is valid — pick the single signature and clamp the active parameter.
    if (cands.length === 1 && cands[0].partial) {
      help.activeSignature = 0;
      help.activeParameter = Math.min(call.argIndex, Math.max(0, cands[0].params.length - 1));
      return help;
    }
    let pick = cands.findIndex((c) => c.params.length === argc);
    if (pick < 0) pick = cands.findIndex((c) => c.params.length >= argc);
    if (pick < 0) pick = cands.length - 1;
    help.activeSignature = pick;
    help.activeParameter = Math.min(call.argIndex, Math.max(0, cands[pick].params.length - 1));
    return help;
  }
}

function register(ctx, service) {
  const md = { triggerCharacters: ['(', ','], retriggerCharacters: [','] };
  ctx.subscriptions.push(vscode.languages.registerSignatureHelpProvider({ language: 'Bytevite' }, new SignatureProvider(service), md));
}

module.exports = { register, SignatureProvider, candidates };
