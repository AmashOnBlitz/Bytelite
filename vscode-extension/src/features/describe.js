'use strict';
const vscode = require('vscode');
const { isArrayType, elemType } = require('../core/symbols');
const { LIBRARIES } = require('../core/stdlib');

const paramList = (params) => params.map((p) => `${p.name}: ${p.type}`).join(', ');

/** One-line declaration text of a callable symbol. */
function fnDecl(sym) {
  if (sym.kind === 'constructor') return `${sym.name}(${paramList(sym.params)})`;
  if (sym.name === 'init' && sym.owner) return `fn init(${paramList(sym.params)})`;
  const prefix = sym.builtin ? 'native fn ' : 'fn ';
  return `${prefix}${sym.name}(${paramList(sym.params)}) -> ${sym.ret}`;
}

function typeSummary(t) {
  const lines = [];
  const head = t.kind === 'struct' ? 'Struct' : 'Class';
  lines.push(`${head} ${t.name} {`);
  for (const f of t.fields) lines.push(`    ${f.isPrivate ? 'private ' : ''}${f.isVar ? 'var' : 'let'} ${f.name}: ${f.type};`);
  for (const i of t.inits) lines.push(`    fn init(${paramList(i.params)})`);
  for (const ms of t.methods.values()) for (const m of ms) lines.push(`    ${m.isPrivate ? 'private ' : ''}fn ${m.name}(${paramList(m.params)}) -> ${m.ret}`);
  if (lines.length > 14) { const extra = lines.length - 13; lines.length = 13; lines.push(`    // … ${extra} more`); }
  lines.push('}');
  return lines.join('\n');
}

function where(sym) {
  if (sym.library) return `*from the \`${sym.library}\` library*`;
  if (sym.file) { const path = require('path'); return `*defined in \`${path.basename(sym.file)}\`*`; }
  return '';
}

/** Rich markdown for any symbol. `opts.cands` lists all overloads when the symbol is a call target. */
function describeSymbol(sym, opts = {}) {
  const md = new vscode.MarkdownString();
  md.isTrusted = false;
  switch (sym.kind) {
    case 'function': case 'method': case 'constructor': {
      md.appendCodeblock(fnDecl(sym), 'Bytevite');
      const others = (opts.cands || []).filter((c) => c !== sym && c.params);
      if (others.length) {
        md.appendMarkdown(`\n*Other overloads*\n`);
        md.appendCodeblock(others.map((o) => fnDecl(o)).join('\n'), 'Bytevite');
      }
      break;
    }
    case 'class': case 'struct': case 'native-class':
      md.appendCodeblock(typeSummary(sym), 'Bytevite');
      break;
    case 'field':
      md.appendCodeblock(`${sym.isPrivate ? 'private ' : ''}${sym.isVar ? 'var' : 'let'} ${sym.owner}.${sym.name}: ${sym.type}`, 'Bytevite');
      break;
    case 'variable': {
      const kw = sym.mutable ? 'var' : 'let';
      const tag = sym.isGlobal ? '(global) ' : '';
      md.appendCodeblock(`${tag}${kw} ${sym.name}: ${sym.type || '?'}`, 'Bytevite');
      if (sym.inferred && sym.type) md.appendMarkdown(`*type inferred*  \n`);
      if (!sym.mutable) md.appendMarkdown('*immutable — cannot be reassigned*  \n');
      break;
    }
    case 'parameter':
      md.appendCodeblock(`(parameter) ${sym.name}: ${sym.type || '?'}`, 'Bytevite');
      break;
    case 'constant':
      md.appendCodeblock(`let ${sym.library}.${sym.name}: Float = ${sym.value}`, 'Bytevite');
      break;
    case 'namespace': {
      const lib = sym.ns && sym.ns.kind === 'library' ? LIBRARIES[sym.ns.name] : null;
      md.appendCodeblock(`import "${sym.name}${lib ? '' : '.byt'}";`, 'Bytevite');
      if (lib) md.appendMarkdown(`${lib.doc}\n\n${lib.functions.length} functions, ${lib.constants.length} constants${lib.classes.length ? `, ${lib.classes.length} class` : ''}`);
      break;
    }
    case 'array-method': {
      const et = isArrayType(sym.arrType) ? elemType(sym.arrType) : 'T';
      const ps = sym.method.params.map((p) => `${p.name}: ${p.type === 'T' ? et : p.type === 'T[]' ? et + '[]' : p.type}`).join(', ');
      const ret = sym.method.sig.split('->')[1].trim().replace(/T/g, et);
      md.appendCodeblock(`(array method) ${sym.name}(${ps}) -> ${ret}`, 'Bytevite');
      md.appendMarkdown(sym.method.doc);
      return md;
    }
    default:
      md.appendCodeblock(String(sym.name), 'Bytevite');
  }
  if (sym.doc) md.appendMarkdown(`\n${sym.doc}\n`);
  const w = where(sym);
  if (w) md.appendMarkdown(`\n${w}`);
  return md;
}

/** Snippet that inserts a call with tab-stops for every parameter. */
function callSnippet(name, params) {
  // The final tab stop ($0) sits inside the parentheses, so the cursor never jumps past the closing bracket.
  if (!params || !params.length) return new vscode.SnippetString(`${name}($0)`);
  return new vscode.SnippetString(`${name}(${params.map((p, i) => `\${${i + 1}:${p.name}}`).join(', ')}$0)`);
}

const sigLabel = (sym) => `${sym.name}(${paramList(sym.params)})${sym.kind === 'constructor' || sym.name === 'init' ? '' : ' -> ' + sym.ret}`;

module.exports = { describeSymbol, fnDecl, callSnippet, sigLabel, paramList, typeSummary };
