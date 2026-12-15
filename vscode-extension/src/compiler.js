'use strict';
/** Runs the real `Bytevite` executable. Nothing here touches the editor, so it is easy to test. */
const cp = require('child_process');
const path = require('path');

const LINE = /^(.*?):(\d+):(\d+):\s+(error|warning)\s+\[(\w+)\]:\s+(.*)$/;

/** Turn compiler output into [{ file, line, column, severity, stage, message }] (1-based line/column). */
function parseOutput(text) {
  const out = [];
  for (const raw of String(text || '').split(/\r?\n/)) {
    const m = LINE.exec(raw);
    if (m) out.push({ file: m[1], line: +m[2], column: +m[3], severity: m[4], stage: m[5], message: m[6] });
  }
  return out;
}

/** Where a build writes the executable. */
function outputPath(file, outputDir) {
  const stem = path.basename(file, path.extname(file));
  const exe = process.platform === 'win32' ? stem + '.exe' : stem;
  return path.join(outputDir || path.dirname(file), exe);
}

/** Arguments for `Bytevite build`. `opts`: { output, optimization, debug, emitIr, extra[] } */
function buildArgs(file, opts = {}) {
  const args = ['build', file];
  if (opts.optimization) args.push('-' + opts.optimization);
  if (opts.debug) args.push('-g');
  if (opts.emitIr) args.push('--emit-ir');
  else if (opts.output) args.push('-o', opts.output);
  for (const e of opts.extra || []) args.push(e);
  return args;
}

/** Run the compiler: resolves { code, stdout, stderr, diagnostics, error }. Never rejects. */
function run(exe, args, { cwd, timeout = 60000 } = {}) {
  return new Promise((resolve) => {
    let child;
    try { child = cp.spawn(exe, args, { cwd, shell: false }); } catch (e) { resolve({ code: -1, stdout: '', stderr: '', diagnostics: [], error: e.message }); return; }
    let stdout = '', stderr = '', done = false;
    const finish = (r) => { if (done) return; done = true; clearTimeout(timer); r.diagnostics = parseOutput(r.stderr + '\n' + r.stdout); resolve(r); };
    const timer = setTimeout(() => { try { child.kill(); } catch { /* already gone */ } finish({ code: -1, stdout, stderr, error: 'the compiler timed out' }); }, timeout);
    child.stdout.on('data', (d) => { stdout += d; });
    child.stderr.on('data', (d) => { stderr += d; });
    child.on('error', (e) => finish({ code: -1, stdout, stderr, error: e.code === 'ENOENT' ? `could not start '${exe}' — set it with "Bytevite: Set Compiler Path"` : e.message }));
    child.on('close', (code) => finish({ code, stdout, stderr }));
  });
}

module.exports = { parseOutput, outputPath, buildArgs, run, LINE };
