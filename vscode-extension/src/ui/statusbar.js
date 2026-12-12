'use strict';
const vscode = require('vscode');
const { TEXT } = require('../config/ui');

function register(ctx, service) {
  const item = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Right, 100);
  item.command = 'bytelite.menu';
  item.name = 'ByteLite';

  const update = () => {
    const ed = vscode.window.activeTextEditor;
    if (!service.cfg().get('statusBar.enabled') || !ed || ed.document.languageId !== 'bytelite') { item.hide(); return; }
    const all = vscode.languages.getDiagnostics(ed.document.uri);
    const e = all.filter((d) => d.severity === vscode.DiagnosticSeverity.Error).length;
    const w = all.filter((d) => d.severity === vscode.DiagnosticSeverity.Warning).length;
    item.text = `${TEXT.statusBar}${e || w ? `  $(error) ${e} $(warning) ${w}` : '  $(check)'}`;
    item.tooltip = TEXT.statusBarTooltip;
    item.backgroundColor = e ? new vscode.ThemeColor('statusBarItem.errorBackground') : undefined;
    item.show();
  };
  ctx.subscriptions.push(
    item,
    vscode.window.onDidChangeActiveTextEditor(update),
    vscode.languages.onDidChangeDiagnostics(update),
    vscode.workspace.onDidChangeConfiguration((e) => { if (e.affectsConfiguration('bytelite')) update(); }),
  );
  update();
  return { item, update };
}

module.exports = { register };
