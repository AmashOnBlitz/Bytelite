'use strict';
/** `bytelite` tasks, so builds can run from tasks.json and use the problem matcher. */
const vscode = require('vscode');
const path = require('path');
const compiler = require('../compiler');
const { targetDoc } = require('../state');

function makeTask(service, def, scope) {
  const cfg = service.cfg();
  const file = def.file;
  const args = compiler.buildArgs(file, {
    output: def.output || compiler.outputPath(file, cfg.get('compiler.outputDir')),
    optimization: def.optimization || cfg.get('compiler.optimization'),
    debug: def.debug !== undefined ? def.debug : cfg.get('compiler.debugInfo'),
    emitIr: def.emitIr, extra: cfg.get('compiler.args'),
  });
  const t = new vscode.Task(def, scope || vscode.TaskScope.Workspace, `${def.emitIr ? 'emit-ir' : 'build'} ${path.basename(file)}`, 'bytelite',
    new vscode.ShellExecution(service.compilerPath(), args), '$bytelite');
  t.group = vscode.TaskGroup.Build;
  // every ByteLite task shares one terminal (with the 'ByteLite Run' terminal that makes two at most)
  t.presentationOptions = { panel: vscode.TaskPanelKind.Shared, clear: true, reveal: vscode.TaskRevealKind.Always, focus: false };
  return t;
}

function register(ctx, service) {
  const provider = {
    provideTasks() {
      const doc = targetDoc();
      return doc ? [makeTask(service, { type: 'bytelite', file: doc.uri.fsPath }), makeTask(service, { type: 'bytelite', file: doc.uri.fsPath, emitIr: true })] : [];
    },
    resolveTask(task) { return task.definition && task.definition.file ? makeTask(service, task.definition, task.scope) : undefined; },
  };
  ctx.subscriptions.push(vscode.tasks.registerTaskProvider('bytelite', provider));
  return provider;
}

module.exports = { register, makeTask };
