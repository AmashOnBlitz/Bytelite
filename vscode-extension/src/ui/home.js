'use strict';
/** The colorful Home panel in the Bytevite sidebar. */
const vscode = require('vscode');
const crypto = require('crypto');
const { homeHtml } = require('./html');
const { currentColors } = require('./colors');
const { targetDoc, state, summaries } = require('../state');

class HomeView {
  constructor(service) { this.service = service; this.view = null; }

  resolveWebviewView(view) {
    this.view = view;
    view.webview.options = { enableScripts: true };
    view.webview.onDidReceiveMessage((m) => {
      if (m.type === 'setting') { if (['menu.suggest', 'menu.openOnFileOpen'].includes(m.key)) vscode.workspace.getConfiguration('Bytevite').update(m.key, !!m.value, vscode.ConfigurationTarget.Global); }
      else if (m.type === 'run') vscode.commands.executeCommand(m.command);
      else if (m.type === 'panel') vscode.commands.executeCommand('Bytevite.menuPanel');
    });
    view.onDidDispose(() => { this.view = null; });
    this.render();
  }

  render() {
    if (!this.view) return;
    const cfg = this.service.cfg();
    const ed = targetDoc() ? { document: targetDoc() } : null;
    const isByt = !!ed;
    let diag = '';
    if (isByt) {
      const all = vscode.languages.getDiagnostics(ed.document.uri);
      const e = all.filter((d) => d.severity === vscode.DiagnosticSeverity.Error).length;
      const w = all.filter((d) => d.severity === vscode.DiagnosticSeverity.Warning).length;
      diag = e || w ? `${e} error${e === 1 ? '' : 's'}, ${w} warning${w === 1 ? '' : 's'}` : 'no problems';
    }
    this.view.webview.html = homeHtml({
      nonce: crypto.randomBytes(16).toString('hex'), cspSource: this.view.webview.cspSource, hasEditor: isByt,
      palette: cfg.get('palette'), colors: currentColors(cfg), compiler: this.service.compilerPath(), diag, build: summaries(null).build,
      prefs: { suggest: cfg.get('menu.suggest'), auto: cfg.get('menu.openOnFileOpen') },
    });
  }
}

function register(ctx, service) {
  const home = new HomeView(service);
  ctx.subscriptions.push(
    vscode.window.registerWebviewViewProvider('Bytevite.home', home),
    vscode.window.onDidChangeActiveTextEditor(() => home.render()),
    state.buildEvent.event(() => home.render()),
    vscode.languages.onDidChangeDiagnostics(() => home.render()),
    vscode.workspace.onDidChangeConfiguration((e) => { if (e.affectsConfiguration('Bytevite')) home.render(); }),
  );
  return home;
}

module.exports = { register, HomeView };
