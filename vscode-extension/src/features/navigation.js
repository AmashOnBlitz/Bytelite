'use strict';
const vscode = require('vscode');
const path = require('path');
const { KEYWORDS } = require('../core/lexer');

const NO_RENAME = new Set(['init', 'self', 'main']);

class Navigation {
  constructor(service) { this.service = service; }

  // ---------- go to definition (also: ctrl+click on an import path)
  provideDefinition(doc, position) {
    const svc = this.service;
    const an = svc.analysis(doc);
    const offset = doc.offsetAt(position);
    for (const imp of an.imports) {
      const n = imp.node;
      if (n.pathStart <= offset && offset <= n.pathEnd && imp.kind === 'module') {
        return new vscode.Location(vscode.Uri.file(imp.resolved), new vscode.Position(0, 0));
      }
    }
    const hit = svc.symbolAt(an, offset);
    if (!hit) return null;
    const sym = hit.sym;
    if (sym.kind === 'namespace') {
      return sym.ns && sym.ns.kind === 'module' ? new vscode.Location(vscode.Uri.file(sym.ns.file), new vscode.Position(0, 0)) : null;
    }
    if (sym.builtin || !sym.file || sym.nameStart === undefined) return null;
    const target = sym.file === doc.uri.fsPath ? an : svc.analysisFor(sym.file);
    if (!target) return null;
    // constructor calls: jump to `init` if the class has one
    return svc.location(target, sym.file, sym.nameStart, sym.nameEnd);
  }

  // ---------- references
  provideReferences(doc, position, context) {
    const svc = this.service;
    const an = svc.analysis(doc);
    const hit = svc.symbolAt(an, doc.offsetAt(position));
    if (!hit || hit.sym.kind === 'namespace') return [];
    const out = [];
    for (const [file, { an: a, uses }] of svc.usesEverywhere(hit.sym, doc.uri.fsPath)) {
      for (const u of uses) {
        if (u.access === 'decl' && !context.includeDeclaration) continue;
        out.push(svc.location(a, file, u.start, u.end));
      }
    }
    return out;
  }

  // ---------- highlights
  provideDocumentHighlights(doc, position) {
    const svc = this.service;
    const an = svc.analysis(doc);
    const hit = svc.symbolAt(an, doc.offsetAt(position));
    if (!hit || hit.sym.kind === 'namespace') return [];
    return svc.usesIn(an, hit.sym).map((u) =>
      new vscode.DocumentHighlight(svc.range(an, u.start, u.end), u.access === 'write' || u.access === 'decl' ? vscode.DocumentHighlightKind.Write : vscode.DocumentHighlightKind.Read));
  }

  // ---------- rename
  prepareRename(doc, position) {
    const svc = this.service;
    const an = svc.analysis(doc);
    const hit = svc.symbolAt(an, doc.offsetAt(position));
    if (!hit) throw new Error('There is nothing to rename here.');
    const s = hit.sym;
    if (s.builtin || s.kind === 'namespace' || s.kind === 'constant') throw new Error(`'${s.name}' comes from the standard library and can't be renamed.`);
    if (NO_RENAME.has(s.name)) throw new Error(`'${s.name}' has a special meaning and can't be renamed.`);
    if (!s.file) throw new Error('This symbol has no declaration in your code.');
    return { range: svc.range(an, hit.start, hit.end), placeholder: s.name };
  }

  provideRenameEdits(doc, position, newName) {
    const svc = this.service;
    if (!/^[A-Za-z_][A-Za-z0-9_]*$/.test(newName)) throw new Error(`'${newName}' is not a valid name (letters, digits and _ only, not starting with a digit).`);
    if (KEYWORDS.has ? KEYWORDS.has(newName) : Object.prototype.hasOwnProperty.call(KEYWORDS, newName)) throw new Error(`'${newName}' is a keyword.`);
    const an = svc.analysis(doc);
    const hit = svc.symbolAt(an, doc.offsetAt(position));
    if (!hit) return null;
    const edit = new vscode.WorkspaceEdit();
    for (const [file, { an: a, uses }] of svc.usesEverywhere(hit.sym, doc.uri.fsPath)) {
      for (const u of uses) edit.replace(vscode.Uri.file(file), svc.range(a, u.start, u.end), newName);
    }
    return edit;
  }
}

function register(ctx, service) {
  const sel = { language: 'bytevite' };
  const nav = new Navigation(service);
  const sub = ctx.subscriptions;
  sub.push(vscode.languages.registerDefinitionProvider(sel, nav));
  sub.push(vscode.languages.registerReferenceProvider(sel, nav));
  sub.push(vscode.languages.registerDocumentHighlightProvider(sel, nav));
  sub.push(vscode.languages.registerRenameProvider(sel, nav));
}

module.exports = { register, Navigation };
