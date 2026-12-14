'use strict';
/** ByteLite extension entry point: creates the service, registers every feature, wires the UI. */
const vscode = require('vscode');
const { LanguageService } = require('./src/service');
const { Diagnostics } = require('./src/features/diagnostics');

async function activate(ctx) {
  const output = vscode.window.createOutputChannel('ByteLite');
  ctx.subscriptions.push(output);

  const service = new LanguageService();
  const state = require('./src/state');
  state.track(ctx);

  // language features. Each one is registered on its own so a failure in one can never stop the
  // rest of the extension (and is reported in the ByteLite output channel instead of vanishing).
  for (const name of ['completion', 'hover', 'signature', 'navigation', 'symbols', 'codeactions', 'formatting', 'smartedit']) {
    try { require('./src/features/' + name).register(ctx, service); }
    catch (err) { output.appendLine(`Could not start "${name}": ${err && err.stack ? err.stack : err}`); }
  }
  const { lenses } = require('./src/features/lenses').register(ctx, service);

  // diagnostics
  const diagnostics = new Diagnostics(service, output);
  diagnostics.register(ctx);
  ctx.subscriptions.push(vscode.workspace.onDidChangeTextDocument((e) => { if (e.document.languageId === 'bytelite') { lenses.refresh(); } }));

  // menu and views
  require('./src/ui/menu').register(ctx, service);
  require('./src/ui/home').register(ctx, service);
  const views = require('./src/ui/trees').register(ctx, service);
  require('./src/ui/statusbar').register(ctx, service);
  require('./src/ui/tasks').register(ctx, service);
  require('./src/ui/commands').register(ctx, { service, diagnostics, output, views });
  const colors = require('./src/ui/colors');

  service.watch(ctx);
  await service.scan();
  diagnostics.recheckAll();
  await colors.register(ctx);
  chooseTheme(ctx, output); // not awaited, so activation doesn't wait for the answer
  output.appendLine('ByteLite is ready.');
}

/** First run only: ask which ByteLite theme to use. Esc keeps the current theme. */
async function chooseTheme(ctx, output) {
  const KEY = 'bytelite.themeAsked';
  if (ctx.globalState.get(KEY)) return;
  try {
    await ctx.globalState.update(KEY, true);
    const pick = await vscode.window.showQuickPick([
      { label: '$(star-full) ByteLite Neon', description: 'Recommended · with Candy code colors', theme: 'ByteLite Neon', candy: true },
      { label: '$(star-full) ByteLite Daylight', description: 'Recommended light theme · with Candy code colors', theme: 'ByteLite Daylight', candy: true },
      { label: 'ByteLite Midnight', description: 'Deep-navy dark theme', theme: 'ByteLite Midnight' },
      { label: 'ByteLite Paper', description: 'Light theme', theme: 'ByteLite Paper' },
    ], {
      title: 'Welcome to ByteLite! Pick your theme',
      placeHolder: 'We recommend Neon or Daylight with Candy colors (Esc keeps your current theme)',
      ignoreFocusOut: true,
    });
    if (!pick) return;
    const global = vscode.ConfigurationTarget.Global;
    if (pick.candy) await vscode.workspace.getConfiguration('bytelite').update('palette', 'candy', global);
    await vscode.workspace.getConfiguration('workbench').update('colorTheme', pick.theme, global);
  } catch (err) {
    output.appendLine(`Could not set the theme: ${err.message}`);
  }
}

function deactivate() {}

module.exports = { activate, deactivate };
