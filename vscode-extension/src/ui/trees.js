'use strict';
/** "Project Files" and "Standard Library" trees. */
const vscode = require('vscode');
const path = require('path');
const { LIBRARIES, LIBRARY_NAMES } = require('../core/stdlib');
const { outline } = require('../features/symbols');
const { callSnippet, paramList } = require('../features/describe');

const TI = vscode.TreeItemCollapsibleState;

class ProjectTree {
  constructor(service) {
    this.service = service;
    this.emitter = new vscode.EventEmitter();
    this.onDidChangeTreeData = this.emitter.event;
  }
  refresh() { this.emitter.fire(); }
  getTreeItem(e) { return e; }

  getChildren(el) {
    const svc = this.service;
    if (!el) {
      const roots = (vscode.workspace.workspaceFolders || []);
      const files = svc.workspaceFiles();
      if (!files.length) return [];
      return files.map((f) => {
        const root = roots.find((r) => f.startsWith(r.uri.fsPath));
        const rel = root ? path.relative(root.uri.fsPath, f) : f;
        const it = new vscode.TreeItem(path.basename(f), TI.Collapsed);
        it.description = path.dirname(rel) === '.' ? '' : path.dirname(rel);
        it.resourceUri = vscode.Uri.file(f);
        it.iconPath = new vscode.ThemeIcon('file-code');
        it.tooltip = f;
        it.contextValue = 'bytFile';
        it.file = f;
        it.command = { command: 'vscode.open', title: 'Open', arguments: [vscode.Uri.file(f)] };
        return it;
      });
    }
    if (el.file) {
      const an = svc.analysisFor(el.file);
      if (!an) return [];
      const ICON = { [vscode.SymbolKind.Function]: 'symbol-function', [vscode.SymbolKind.Class]: 'symbol-class', [vscode.SymbolKind.Struct]: 'symbol-struct', [vscode.SymbolKind.Module]: 'package', [vscode.SymbolKind.Variable]: 'symbol-variable', [vscode.SymbolKind.Constant]: 'symbol-constant' };
      return outline(an).map((o) => {
        const it = new vscode.TreeItem(o.name, TI.None);
        it.description = o.detail;
        it.iconPath = new vscode.ThemeIcon(ICON[o.kind] || 'symbol-misc');
        const r = svc.range(an, o.nameStart, o.nameEnd);
        it.command = { command: 'vscode.open', title: 'Go to', arguments: [vscode.Uri.file(el.file), { selection: r }] };
        return it;
      });
    }
    return [];
  }
}

class LibraryTree {
  constructor() {
    this.emitter = new vscode.EventEmitter();
    this.onDidChangeTreeData = this.emitter.event;
  }
  refresh() { this.emitter.fire(); }
  getTreeItem(e) { return e; }

  getChildren(el) {
    if (!el) {
      return LIBRARY_NAMES.map((name) => {
        const lib = LIBRARIES[name];
        const it = new vscode.TreeItem(name, TI.Collapsed);
        it.description = name === 'prelude' ? 'always on' : `import "${name}";`;
        it.tooltip = new vscode.MarkdownString(lib.doc);
        it.iconPath = new vscode.ThemeIcon(lib.icon || 'library');
        it.lib = name;
        return it;
      });
    }
    if (!el.lib) return [];
    const lib = LIBRARIES[el.lib];
    const out = [];
    const member = (name, icon, desc, doc, snippet, sig) => {
      const it = new vscode.TreeItem(name, TI.None);
      it.description = desc; it.iconPath = new vscode.ThemeIcon(icon);
      it.tooltip = new vscode.MarkdownString(`\`${sig}\`\n\n${doc}`);
      it.contextValue = 'libraryMember';
      it.snippet = snippet; it.sig = sig; it.library = el.lib;
      return it;
    };
    for (const f of lib.functions) {
      const s = f.sigs[0];
      out.push(member(f.name, 'symbol-function', `(${paramList(s.params)}) -> ${s.ret}${f.sigs.length > 1 ? `  +${f.sigs.length - 1}` : ''}`, f.doc, callSnippet(f.name, s.params).value, `${f.name}(${paramList(s.params)}) -> ${s.ret}`));
    }
    for (const c of lib.constants) out.push(member(c.name, 'symbol-constant', `= ${c.value}`, c.doc, c.name, `${c.name}: Float = ${c.value}`));
    for (const c of lib.classes) out.push(member(c.name, 'symbol-class', 'class', c.doc, `${c.name}($1)`, c.name));
    return out;
  }
}

function register(ctx, service) {
  const project = new ProjectTree(service), library = new LibraryTree();
  ctx.subscriptions.push(
    vscode.window.createTreeView('Bytevite.project', { treeDataProvider: project, showCollapseAll: true }),
    vscode.window.createTreeView('Bytevite.library', { treeDataProvider: library, showCollapseAll: true }),
    service.onFilesChanged(() => project.refresh()),
    vscode.workspace.onDidSaveTextDocument((d) => { if (d.languageId === 'Bytevite') project.refresh(); }),
  );
  return { project, library };
}

module.exports = { register, ProjectTree, LibraryTree };
