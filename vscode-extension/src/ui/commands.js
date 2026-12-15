'use strict';
/** Every command in the manifest: build, run, emit IR, new file, imports, colors, setup. */
const vscode = require('vscode');
const path = require('path');
const fs = require('fs');
const compiler = require('../compiler');
const colors = require('./colors');
const { targetDoc, state } = require('../state');
const { TEMPLATES, LINKS } = require('../config/ui');
const { LIBRARIES, LIBRARY_NAMES } = require('../core/stdlib');
const { importEdit, organizeEdits } = require('../features/codeactions');

function register(ctx, { service, diagnostics, output, views }) {
  const reg = (id, fn) => ctx.subscriptions.push(vscode.commands.registerCommand(id, fn));

  const need = (arg) => {
    const doc = targetDoc(arg);
    if (!doc) vscode.window.showInformationMessage('Open a Bytevite (.byt) file first.');
    return doc;
  };
  const trusted = () => {
    if (vscode.workspace.isTrusted) return true;
    vscode.window.showWarningMessage('Trust this workspace to run the Bytevite compiler.');
    return false;
  };
  const show = (text, language) => vscode.workspace.openTextDocument({ content: text, language }).then((d) => vscode.window.showTextDocument(d, { preview: false, viewColumn: state.panelColumn || vscode.ViewColumn.Beside }));

  // ------------------------------------------------------------ run in a reusable terminal
  let runTerminal = null;
  const shellKind = () => {
    const sh = path.basename(vscode.env.shell || '').toLowerCase();
    if (/pwsh|powershell/.test(sh)) return 'pwsh';
    if (/^cmd/.test(sh) || (!sh && process.platform === 'win32')) return 'cmd';
    return 'posix';
  };
  function runCommandLine(exe, clear) {
    switch (shellKind()) {
      case 'pwsh': return `${clear ? 'Clear-Host; ' : ''}& '${exe.replace(/'/g, "''")}'`;
      case 'cmd': return `${clear ? 'cls && ' : ''}"${exe}"`;
      default: return `${clear ? 'clear; ' : ''}'${exe.replace(/'/g, "'\\''")}'`;
    }
  }
  /** Runs the executable in one long-lived terminal: no task wrapper, no "press any key to close". */
  function runInTerminal(exe, cwd) {
    if (!runTerminal || runTerminal.exitStatus !== undefined) runTerminal = vscode.window.terminals.find((t) => t.name === 'Bytevite Run' && t.exitStatus === undefined) || null;
    if (!runTerminal) runTerminal = vscode.window.createTerminal({ name: 'Bytevite Run', cwd });
    runTerminal.show(true);
    runTerminal.sendText(runCommandLine(exe, service.cfg().get('run.clearTerminal')), true);
  }
  ctx.subscriptions.push(vscode.window.onDidCloseTerminal((t) => { if (t === runTerminal) runTerminal = null; }));

  /** True when `exe` exists and is newer than the source file and every .byt file it imports. */
  function isFresh(doc, exe) {
    try {
      const built = fs.statSync(exe).mtimeMs;
      const files = [doc.uri.fsPath];
      for (const i of service.analysis(doc).imports) if (i.resolved) files.push(i.resolved);
      return files.every((f) => fs.statSync(f).mtimeMs <= built);
    } catch { return false; }
  }

  // ------------------------------------------------------------ build / run / ir
  async function build(arg, { run = false, options = {} } = {}) {
    const doc = need(arg);
    if (!doc || !trusted()) return null;
    if (doc.isDirty) await doc.save();
    const cfg = service.cfg();
    const file = doc.uri.fsPath;
    const out = compiler.outputPath(file, cfg.get('compiler.outputDir'));
    if (run && cfg.get('run.skipBuildIfFresh') && !options.force && isFresh(doc, out)) {
      vscode.window.setStatusBarMessage(`$(play) Running ${path.basename(out)} (up to date)`, 2500);
      state.lastBuild = { file: path.basename(file), ok: true, ms: 0, upToDate: true }; state.buildEvent.fire();
      runInTerminal(out, path.dirname(file));
      return { code: 0, stdout: '', stderr: '', diagnostics: [], skipped: true };
    }
    const args = compiler.buildArgs(file, {
      output: out, optimization: options.optimization || cfg.get('compiler.optimization'),
      debug: options.debug !== undefined ? options.debug : cfg.get('compiler.debugInfo'), extra: cfg.get('compiler.args'),
    });
    output.appendLine(`$ ${service.compilerPath()} ${args.join(' ')}`);
    const t0 = Date.now();
    const res = await vscode.window.withProgress({ location: vscode.ProgressLocation.Notification, title: `Bytevite: building ${path.basename(file)}…` },
      () => compiler.run(service.compilerPath(), args, { cwd: path.dirname(file), timeout: 120000 }));
    state.lastBuild = { file: path.basename(file), ok: res.code === 0 && !res.error, ms: Date.now() - t0 };
    state.buildEvent.fire();
    if (res.stdout) output.appendLine(res.stdout);
    if (res.stderr) output.appendLine(res.stderr);
    if (res.error) { vscode.window.showErrorMessage(`Bytevite: ${res.error}`, 'Set Compiler Path').then((c) => c && vscode.commands.executeCommand('Bytevite.setCompilerPath')); return res; }
    const shown = diagnostics.publish(doc, res);
    if (res.code !== 0) {
      const n = Math.max(shown.length, res.diagnostics.length);
      vscode.window.showErrorMessage(`Bytevite: build failed${n ? ` (${n} problem${n === 1 ? '' : 's'})` : ''}`, 'Show Problems').then((c) => c && vscode.commands.executeCommand('workbench.actions.view.problems'));
      return res;
    }
    vscode.window.setStatusBarMessage(`$(check) Built ${path.basename(out)}`, 4000);
    if (run) {
      runInTerminal(out, path.dirname(file));
    }
    return res;
  }

  reg('Bytevite.build', (a) => build(a));
  reg('Bytevite.stop', () => {
    if (runTerminal && runTerminal.exitStatus === undefined) { runTerminal.sendText('\x03', false); runTerminal.show(true); vscode.window.setStatusBarMessage('$(debug-stop) Sent Ctrl+C to the running program', 2500); }
    else vscode.window.showInformationMessage('Nothing is running.');
  });
  reg('Bytevite.buildRun', (a) => build(a, { run: true }));
  reg('Bytevite.buildWith', async (a) => {
    const cfg = service.cfg();
    const opt = await vscode.window.showQuickPick(
      ['O0', 'O1', 'O2', 'O3'].map((o) => ({ label: o, description: { O0: 'no optimization', O1: 'basic', O2: 'full (default)', O3: 'aggressive' }[o], picked: o === cfg.get('compiler.optimization') })),
      { title: 'Optimization level' });
    if (!opt) return;
    const dbg = await vscode.window.showQuickPick([{ label: 'No debug info', v: false }, { label: 'With debug info (-g)', v: true }], { title: 'Debug info' });
    if (!dbg) return;
    const how = await vscode.window.showQuickPick([{ label: '$(tools) Build', run: false }, { label: '$(play) Build & Run', run: true }], { title: 'Then…' });
    if (!how) return;
    await build(a, { run: how.run, options: { optimization: opt.label, debug: dbg.v, force: true } });
  });

  async function dump(arg, extra, language, title) {
    const doc = need(arg);
    if (!doc || !trusted()) return;
    if (doc.isDirty) await doc.save();
    const args = ['build', doc.uri.fsPath, ...extra];
    output.appendLine(`$ ${service.compilerPath()} ${args.join(' ')}`);
    const res = await compiler.run(service.compilerPath(), args, { cwd: path.dirname(doc.uri.fsPath) });
    if (res.error) { vscode.window.showErrorMessage(`Bytevite: ${res.error}`); return; }
    const hasDiag = diagnostics.publish(doc, res).length > 0;
    const text = res.stdout || res.stderr;
    if (!text.trim()) { vscode.window.showInformationMessage(`${title}: the compiler printed nothing.`); return; }
    if (res.code !== 0 && hasDiag) vscode.window.showWarningMessage(`${title}: the compiler reported problems — see the Problems panel.`);
    await show(text, language);
  }
  reg('Bytevite.emitIr', (a) => dump(a, ['--emit-ir'], 'llvm', 'Emit IR'));
  reg('Bytevite.dumpTokens', (a) => dump(a, ['--tokens'], 'plaintext', 'Tokens'));
  reg('Bytevite.dumpAst', (a) => dump(a, ['--ast'], 'plaintext', 'AST'));

  reg('Bytevite.checkFile', async (a) => {
    const doc = need(a);
    if (!doc || !trusted()) return;
    if (doc.isDirty) await doc.save();
    const res = await diagnostics.runCompiler(doc);
    if (res.error) { vscode.window.showErrorMessage(`Bytevite: ${res.error}`); return; }
    const n = res.diagnostics.length;
    if (res.code === 0 && !n) vscode.window.showInformationMessage('Bytevite: the compiler found no problems.');
    else vscode.window.showWarningMessage(`Bytevite: the compiler reported ${n} problem${n === 1 ? '' : 's'}.`, 'Show Problems').then((c) => c && vscode.commands.executeCommand('workbench.actions.view.problems'));
  });

  // ------------------------------------------------------------ files and imports
  reg('Bytevite.newFile', async (arg) => {
    let dir = null;
    if (arg && arg.fsPath) { try { const st = await vscode.workspace.fs.stat(arg); dir = st.type & vscode.FileType.Directory ? arg.fsPath : path.dirname(arg.fsPath); } catch { dir = null; } }
    if (!dir) { const d = targetDoc(); dir = d ? path.dirname(d.uri.fsPath) : (vscode.workspace.workspaceFolders || [])[0] && vscode.workspace.workspaceFolders[0].uri.fsPath; }
    if (!dir) { vscode.window.showInformationMessage('Open a folder first.'); return; }
    let name = await vscode.window.showInputBox({ title: 'New Bytevite file', prompt: `Created in ${dir}`, value: 'main.byt', valueSelection: [0, 4], validateInput: (v) => (/^[^\\/:*?"<>|]+$/.test(v.trim()) ? null : 'Not a valid file name') });
    if (!name) return;
    name = name.trim(); if (!name.endsWith('.byt')) name += '.byt';
    const tpl = await vscode.window.showQuickPick(Object.keys(TEMPLATES), { title: 'Template' });
    if (tpl === undefined) return;
    const uri = vscode.Uri.file(path.join(dir, name));
    try { await vscode.workspace.fs.stat(uri); vscode.window.showWarningMessage(`${name} already exists.`); await vscode.window.showTextDocument(uri); return; } catch { /* free to create */ }
    await vscode.workspace.fs.writeFile(uri, Buffer.from(TEMPLATES[tpl], 'utf8'));
    await service.scan();
    await vscode.window.showTextDocument(await vscode.workspace.openTextDocument(uri));
  });

  reg('Bytevite.insertImport', async (a) => {
    const doc = need(a);
    if (!doc) return;
    const an = service.analysis(doc);
    const have = new Set(an.imports.map((i) => i.path));
    const items = LIBRARY_NAMES.filter((n) => n !== 'prelude' && !have.has(n)).map((n) => ({ label: n, description: 'standard library', detail: LIBRARIES[n].doc, path: n }));
    for (const f of service.workspaceFiles()) {
      if (f === doc.uri.fsPath) continue;
      const rel = path.relative(path.dirname(doc.uri.fsPath), f).split(path.sep).join('/');
      if (!have.has(rel)) items.push({ label: rel, description: 'file', path: rel });
    }
    const pick = await vscode.window.showQuickPick(items, { title: 'Insert import', placeHolder: 'Library or file' });
    if (!pick) return;
    const edit = new vscode.WorkspaceEdit();
    edit.set(doc.uri, [importEdit(doc, an, pick.path)]);
    await vscode.workspace.applyEdit(edit);
  });

  reg('Bytevite.organizeImports', async (a) => {
    const doc = need(a);
    if (!doc) return;
    const e = organizeEdits(doc, service.analysis(doc));
    if (!e) { vscode.window.setStatusBarMessage('Imports are already organized', 2500); return; }
    const edit = new vscode.WorkspaceEdit(); edit.set(doc.uri, [e]);
    await vscode.workspace.applyEdit(edit);
  });

  // ------------------------------------------------------------ colors
  reg('Bytevite.setFontSize', async () => {
    const cfg = vscode.workspace.getConfiguration();
    const cur = (cfg.get('[Bytevite]') || {})['editor.fontSize'] || 15;
    const v = await vscode.window.showInputBox({ title: 'Bytevite editor font size', value: String(cur), prompt: 'Size in pixels (8–40). Applies to .byt files only.', validateInput: (t) => (/^\d+$/.test(t) && +t >= 8 && +t <= 40 ? null : 'Enter a number between 8 and 40') });
    if (!v) return;
    await cfg.update('[Bytevite]', Object.assign({}, cfg.get('[Bytevite]'), { 'editor.fontSize': +v }), vscode.ConfigurationTarget.Global);
  });
  reg('Bytevite.selectPalette', () => colors.selectPalette());
  reg('Bytevite.customizeColors', () => colors.customizeColors());
  reg('Bytevite.resetColors', () => colors.resetColors());

  // ------------------------------------------------------------ setup
  reg('Bytevite.setCompilerPath', async () => {
    const how = await vscode.window.showQuickPick([
      { label: '$(folder-opened) Browse…', id: 'browse' }, { label: '$(edit) Type a path or command', id: 'type' }, { label: '$(search) Use "Bytevite" from PATH', id: 'path' },
    ], { title: 'Bytevite compiler' });
    if (!how) return;
    let value;
    if (how.id === 'path') value = 'Bytevite';
    else if (how.id === 'type') value = await vscode.window.showInputBox({ title: 'Compiler path', value: service.compilerPath(), prompt: 'Full path to the Bytevite executable' });
    else { const r = await vscode.window.showOpenDialog({ canSelectMany: false, title: 'Select the Bytevite executable' }); value = r && r[0] && r[0].fsPath; }
    if (!value) return;
    await service.cfg().update('compiler.path', value, vscode.ConfigurationTarget.Global);
    const res = await compiler.run(value, [], { timeout: 8000 });
    if (res.error) vscode.window.showWarningMessage(`Saved, but: ${res.error}`);
    else vscode.window.showInformationMessage(`Bytevite compiler set to ${value}`);
    service.invalidate();
    diagnostics.recheckAll();
  });

  reg('Bytevite.openSpec', async () => {
    const uri = vscode.Uri.file(path.join(ctx.extensionPath, LINKS.spec));
    await vscode.commands.executeCommand('markdown.showPreview', uri);
  });
  reg('Bytevite.openWalkthrough', () => vscode.commands.executeCommand('workbench.action.openWalkthrough', 'Bytevite.Bytevite#Bytevite.start', false));

  reg('Bytevite.restart', async () => {
    service.invalidate();
    await service.scan();
    diagnostics.recheckAll();
    if (views) { views.project.refresh(); views.library.refresh(); }
    vscode.window.setStatusBarMessage('Bytevite analysis restarted', 2500);
  });
  reg('Bytevite.refreshViews', async () => { await service.scan(); if (views) { views.project.refresh(); views.library.refresh(); } });

  reg('Bytevite.libraryInsert', async (item) => {
    const ed = vscode.window.activeTextEditor || null;
    if (!item || !ed) { vscode.window.showInformationMessage('Open a Bytevite file to insert into.'); return; }
    const text = item.library && item.library !== 'prelude' && !/^[A-Z]/.test(item.label) ? `${item.library}.${item.snippet}` : item.snippet;
    await ed.insertSnippet(new vscode.SnippetString(text));
    const an = service.analysis(ed.document);
    if (item.library && item.library !== 'prelude' && !an.env.libs.has(item.library)) {
      const edit = new vscode.WorkspaceEdit(); edit.set(ed.document.uri, [importEdit(ed.document, an, item.library)]);
      await vscode.workspace.applyEdit(edit);
    }
  });
  reg('Bytevite.libraryCopy', async (item) => { if (item) { await vscode.env.clipboard.writeText(item.sig); vscode.window.setStatusBarMessage('Copied', 1500); } });
  reg('Bytevite.showReferences', (uri, pos, locs) => vscode.commands.executeCommand('editor.action.showReferences', uri, pos, locs));

  return { build };
}

module.exports = { register };
