'use strict';
/** Applies the ByteVite palette. Only rules named `bytevite-managed:*` are ever replaced; your own rules stay. */
const vscode = require('vscode');
const { CATEGORIES, PALETTES, resolvePalette, textMateRules, semanticRules } = require('../features/palettes');

const MANAGED = 'bytevite-managed:';

function themeKind() {
  const k = vscode.window.activeColorTheme && vscode.window.activeColorTheme.kind;
  return k === vscode.ColorThemeKind.Light || k === vscode.ColorThemeKind.HighContrastLight ? 'light' : 'dark';
}

/** `function` -> `function:bytevite`; `type:defaultLibrary` -> `type.defaultLibrary:bytevite` */
function scopeToLanguage(key) {
  const [base, mod] = key.split(':');
  return (mod ? `${base}.${mod}` : base) + ':bytevite';
}

function currentColors(cfg) {
  return resolvePalette(cfg.get('palette'), themeKind(), cfg.get('colors.overrides'));
}

async function apply() {
  const cfg = vscode.workspace.getConfiguration('bytevite');
  const ed = vscode.workspace.getConfiguration('editor');
  const tok = JSON.parse(JSON.stringify(ed.get('tokenColorCustomizations') || {}));
  const sem = JSON.parse(JSON.stringify(ed.get('semanticTokenColorCustomizations') || {}));
  const rules = (tok.textMateRules || []).filter((r) => !(r.name || '').startsWith(MANAGED));
  const semRules = {};
  for (const [k, v] of Object.entries(sem.rules || {})) if (!(v && v.__managed)) semRules[k] = v;

  if (cfg.get('colors.apply')) {
    const colors = currentColors(cfg);
    rules.push(...textMateRules(colors));
    const mine = semanticRules(colors);
    for (const [k, v] of Object.entries(mine)) semRules[scopeToLanguage(k)] = Object.assign({}, v);
    tok.textMateRules = rules;
    sem.rules = semRules; sem.enabled = sem.enabled === undefined ? true : sem.enabled;
  } else {
    tok.textMateRules = rules;
    sem.rules = Object.fromEntries(Object.entries(semRules).filter(([k]) => !k.endsWith(':bytevite')));
  }
  await ed.update('tokenColorCustomizations', tok, vscode.ConfigurationTarget.Global);
  await ed.update('semanticTokenColorCustomizations', sem, vscode.ConfigurationTarget.Global);
}

async function selectPalette() {
  const cfg = vscode.workspace.getConfiguration('bytevite');
  const now = cfg.get('palette');
  const pick = await vscode.window.showQuickPick(
    Object.entries(PALETTES).map(([id, p]) => ({ label: `${id === now ? '$(check) ' : ''}${p.label}`, description: p.description, id })),
    { title: 'ByteVite color palette', placeHolder: 'Pick a palette' });
  if (!pick) return;
  await cfg.update('palette', pick.id, vscode.ConfigurationTarget.Global);
  await cfg.update('colors.apply', true, vscode.ConfigurationTarget.Global);
  await apply();
  vscode.window.setStatusBarMessage(`ByteVite palette: ${pick.label.replace('$(check) ', '')}`, 3000);
}

async function customizeColors() {
  const cfg = vscode.workspace.getConfiguration('bytevite');
  const colors = currentColors(cfg);
  const cat = await vscode.window.showQuickPick(
    CATEGORIES.map((c) => ({ label: c.label, description: colors[c.id], id: c.id })),
    { title: 'Customize ByteVite colors', placeHolder: 'Which kind of code?' });
  if (!cat) return;
  const value = await vscode.window.showInputBox({
    title: `Color for ${cat.label}`, value: colors[cat.id], prompt: 'Hex color such as #FF5C9E (empty = back to the palette color)',
    validateInput: (v) => (v === '' || /^#([0-9A-Fa-f]{3}|[0-9A-Fa-f]{6})$/.test(v) ? null : 'Use a hex color like #FF5C9E'),
  });
  if (value === undefined) return;
  const overrides = Object.assign({}, cfg.get('colors.overrides'));
  if (value === '') delete overrides[cat.id]; else overrides[cat.id] = value;
  await cfg.update('colors.overrides', overrides, vscode.ConfigurationTarget.Global);
  await apply();
}

async function resetColors() {
  await vscode.workspace.getConfiguration('bytevite').update('colors.overrides', {}, vscode.ConfigurationTarget.Global);
  await apply();
  vscode.window.setStatusBarMessage('ByteVite colors reset to the palette', 3000);
}

function register(ctx) {
  ctx.subscriptions.push(
    vscode.window.onDidChangeActiveColorTheme(() => apply()),
    vscode.workspace.onDidChangeConfiguration((e) => { if (e.affectsConfiguration('bytevite.palette') || e.affectsConfiguration('bytevite.colors')) apply(); }),
  );
  return apply();
}

module.exports = { apply, register, selectPalette, customizeColors, resetColors, currentColors, scopeToLanguage };
