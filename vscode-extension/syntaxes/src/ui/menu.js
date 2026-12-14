'use strict';
/** The menu: a floating panel (default) or a quick-pick, chosen by `bytelite.menu.style`. */
const vscode = require('vscode');
const crypto = require('crypto');
const { MENU, TEXT } = require('../config/ui');
const { menuHtml } = require('./html');

const { targetDoc, state, summaries } = require('../state');
const hasEditor = () => !!targetDoc();
/** Settings the panel's toggles may change. */
const PREFS = ['menu.suggest', 'menu.openOnFileOpen'];
const nonce = () => crypto.randomBytes(16).toString('hex');

class MenuPanel {
  constructor(service) { this.panel = null; this.service = service; }

  async show() {
    const cfg = vscode.workspace.getConfiguration('bytelite');
    if (this.panel) { this.panel.reveal(undefined, true); this.render(); return; }
    if (this.creating) return;
    this.creating = true;
    try {
      // With a single editor open, lay out the slim side column first so the panel is born at its final size
      // (no flash of a half-screen panel that then shrinks).
      let column = vscode.ViewColumn.Beside;
      if (vscode.window.tabGroups.all.length === 1 && !cfg.get('menu.openInNewWindow')) {
        const pct = Math.min(70, Math.max(15, Number(cfg.get('menu.panelWidth')) || 28)) / 100;
        await vscode.commands.executeCommand('vscode.setEditorLayout', { orientation: 0, groups: [{ size: 1 - pct }, { size: pct }] });
        column = vscode.ViewColumn.Two;
      }
      if (this.panel) return;
      this.panel = vscode.window.createWebviewPanel('bytelite.menu', TEXT.menuTitle, { viewColumn: column, preserveFocus: true }, { enableScripts: true, retainContextWhenHidden: true });
    } finally { this.creating = false; }
    state.panelColumn = this.panel.viewColumn || null;
    this.panel.onDidDispose(() => { this.panel = null; state.panelColumn = null; });
    this.panel.onDidChangeViewState((e) => { state.panelColumn = e.webviewPanel.viewColumn || null; });
    this.panel.webview.onDidReceiveMessage(async (m) => {
      if (m.type === 'popout') { await vscode.commands.executeCommand('workbench.action.moveEditorToNewWindow'); return; }
      if (m.type === 'setting') { if (PREFS.includes(m.key)) await vscode.workspace.getConfiguration('bytelite').update(m.key, !!m.value, vscode.ConfigurationTarget.Global); return; }
      if (m.type !== 'run' || !MENU.some((i) => i.command === m.command)) return;
      // the panel stays open; the command runs against the user's file, not this panel
      await vscode.commands.executeCommand(m.command);
    });
    this.render();
    if (cfg.get('menu.openInNewWindow')) vscode.commands.executeCommand('workbench.action.moveEditorToNewWindow');
  }

  render() {
    if (!this.panel) return;
    const doc = targetDoc();
    const n = nonce();
    this.panel.webview.html = menuHtml({
      nonce: n, cspSource: this.panel.webview.cspSource, hasEditor: hasEditor(),
      file: doc ? require('path').basename(doc.uri.fsPath) : '', compiler: this.service ? this.service.compilerPath() : '', ...summaries(doc),
      prefs: { suggest: vscode.workspace.getConfiguration('bytelite').get('menu.suggest'), auto: vscode.workspace.getConfiguration('bytelite').get('menu.openOnFileOpen') },
    });
  }
}

async function quickPick() {
  const items = [];
  let group = null;
  for (const i of MENU) {
    if (i.needsEditor && !hasEditor()) continue;
    if (i.group !== group) { group = i.group; items.push({ label: group, kind: vscode.QuickPickItemKind.Separator }); }
    items.push({ label: `$(${i.codicon}) ${i.label}`, description: i.hint || '', command: i.command });
  }
  const pick = await vscode.window.showQuickPick(items, { title: TEXT.quickPickTitle, placeHolder: TEXT.quickPickPlaceholder, matchOnDescription: true });
  if (pick && pick.command) await vscode.commands.executeCommand(pick.command);
}

function register(ctx, service) {
  const panel = new MenuPanel(service);
  ctx.subscriptions.push(
    vscode.commands.registerCommand('bytelite.menu', () => (vscode.workspace.getConfiguration('bytelite').get('menu.style') === 'quickPick' ? quickPick() : panel.show())),
    vscode.commands.registerCommand('bytelite.menuPanel', () => panel.show()),
    vscode.commands.registerCommand('bytelite.menuQuickPick', () => quickPick()),
    vscode.commands.registerCommand('bytelite.menuWindow', async () => { panel.show(); await vscode.commands.executeCommand('workbench.action.moveEditorToNewWindow'); }),
    vscode.window.onDidChangeActiveTextEditor(() => panel.render()),
    vscode.workspace.onDidChangeConfiguration((e) => { if (e.affectsConfiguration('bytelite')) panel.render(); }),
    state.buildEvent.event(() => panel.render()),
    vscode.languages.onDidChangeDiagnostics(() => { clearTimeout(panel.timer); panel.timer = setTimeout(() => panel.render(), 250); }),
  );
  // Open the panel when a .byt file opens; close it when you switch to a non-ByteLite file or no .byt file is open.
  let auto = false, opening = false;
  let switches = 0, lastDoc = null, threshold = 3;
  let kind = null; // kind of the last real file you were in: 'byt' | 'other'
  const isByt = (uri) => uri && /\.byt$/i.test(uri.path);
  const anyByt = () => vscode.window.tabGroups.all.some((g) => g.tabs.some((t) => t.input instanceof vscode.TabInputText && isByt(t.input.uri)));
  // one timer, one decision: tab events and editor events both just ask "should it close now?"
  let closeTimer;
  const evaluateClose = () => {
    clearTimeout(closeTimer);
    closeTimer = setTimeout(() => {
      if (panel.panel && (kind === 'other' || (kind !== 'manual' && !anyByt()))) { panel.panel.dispose(); auto = false; opening = false; }
    }, 350);
  };
  const onEditor = (ed) => {
    if (!ed) return; // focus moved to a webview (e.g. the panel itself): not a file switch
    const doc = ed.document;
    if (doc.uri.scheme !== 'file') return; // scratch tabs such as IR / AST output never count
    if (doc.languageId !== 'bytelite') { kind = 'other'; evaluateClose(); return; }
    kind = 'byt';
    clearTimeout(closeTimer);
    const cfg = vscode.workspace.getConfiguration('bytelite');
    if (!auto && !panel.panel && cfg.get('menu.openOnFileOpen') && cfg.get('menu.style') !== 'quickPick') {
      auto = true; opening = true;
      setTimeout(() => { opening = false; if (!panel.panel) panel.show(); }, 150);
    }
    if (doc === lastDoc) return;
    lastDoc = doc;
    if (panel.panel || opening) return; // the panel is (about to be) open: no reminder needed
    if (cfg.get('menu.suggest') && ++switches >= threshold) { switches = 0; threshold = threshold === 3 ? 4 : 3; setTimeout(() => suggest(), 1200); }
  };
  /** Gentle reminder, every 3-4 switches between .byt files while the panel is closed. */
  async function suggest() {
    const cfg = vscode.workspace.getConfiguration('bytelite');
    if (panel.panel || !cfg.get('menu.suggest')) return;
    const pick = await vscode.window.showInformationMessage('Tip: the ByteLite panel puts Build & Run, Stop, problems and compiler status one click away.', 'Open Panel', 'Not now', "Don't remind me");
    if (pick === 'Open Panel') panel.show();
    else if (pick === "Don't remind me") await cfg.update('menu.suggest', false, vscode.ConfigurationTarget.Global);
  }
  // opening the panel by hand while in a non-ByteLite file keeps it open until your next file switch
  const origShow = panel.show.bind(panel);
  panel.show = () => { if (!opening && kind !== 'byt') kind = 'manual'; return origShow(); };
  onEditor(vscode.window.activeTextEditor);
  ctx.subscriptions.push(
    vscode.window.onDidChangeActiveTextEditor(onEditor),
    vscode.window.tabGroups.onDidChangeTabs(() => { if (panel.panel) evaluateClose(); }),
  );
  return { panel };
}

module.exports = { register, quickPick, MenuPanel };
