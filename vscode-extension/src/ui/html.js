'use strict';
/** HTML for the floating menu and the Home sidebar. Plain strings, so tests can read them. */
const { TEXT, MENU } = require('../config/ui');

const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));

/** 16x16 line icons (stroke = currentColor), keyed by the `icon` names used in config/ui.js. */
const ICONS = {
  rocket: '<path d="M4.5 2.8v10.4L13 8z"/>',
  hammer: '<path d="M9.5 2.5l4 4-1.8 1.8-4-4z"/><path d="M8 5.5L2.5 11a1.4 1.4 0 002 2L10 7.5"/>',
  gear: '<circle cx="8" cy="8" r="2.3"/><path d="M8 1.5v2M8 12.5v2M1.5 8h2M12.5 8h2M3.4 3.4l1.4 1.4M11.2 11.2l1.4 1.4M3.4 12.6l1.4-1.4M11.2 4.8l1.4-1.4"/>',
  scroll: '<path d="M4 1.5h5l3 3v10H4z"/><path d="M9 1.5v3h3M6 8h4M6 10.5h4"/>',
  check: '<path d="M3 8.5l3.2 3L13 4.5"/>',
  tokens: '<path d="M5.5 4L2 8l3.5 4M10.5 4L14 8l-3.5 4"/>',
  tree: '<rect x="6" y="1.5" width="4" height="3"/><rect x="1.5" y="11.5" width="4" height="3"/><rect x="10.5" y="11.5" width="4" height="3"/><path d="M8 4.5v3M3.5 11.5v-4h9v4"/>',
  file: '<path d="M4 1.5h5l3 3v10H4z"/><path d="M9 1.5v3h3M8 7.5v4M6 9.5h4"/>',
  package: '<path d="M2 5l6-3 6 3v6l-6 3-6-3z"/><path d="M2 5l6 3 6-3M8 8v6"/>',
  sort: '<path d="M2 4h12M2 8h8M2 12h5"/>',
  palette: '<circle cx="8" cy="8" r="6.2"/><circle cx="5.2" cy="7" r=".6"/><circle cx="8" cy="4.8" r=".6"/><circle cx="10.8" cy="7" r=".6"/>',
  brush: '<path d="M3 13c2 0 3-1 3-2.5L12.5 3l1 1L7 10.5C7 12 5.5 13 3 13z"/>',
  undo: '<path d="M5 3L2.5 6 5 9M2.5 6H9a4 4 0 010 8H6"/>',
  folder: '<path d="M1.5 3.5h4.2l1.5 1.5h7.3v8h-13z"/>',
  book: '<path d="M2 3h5a1 1 0 011 1v9a1 1 0 00-1-1H2zM14 3H9a1 1 0 00-1 1v9a1 1 0 011-1h5z"/>',
  cap: '<path d="M1 6l7-3.5L15 6l-7 3.5zM4 8v3c2 1.5 6 1.5 8 0V8"/>',
  refresh: '<path d="M13 8a5 5 0 10-1.6 3.7M13 3v3.5H9.5"/>',
  stop: '<rect x="4" y="4" width="8" height="8" rx="1"/>',
  window: '<rect x="2" y="3" width="12" height="10" rx="1"/><path d="M2 6h12"/>',
};
const icon = (name) => `<svg class="ico" viewBox="0 0 16 16" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${ICONS[name] || ''}</svg>`;

function groups(items) {
  const out = new Map();
  for (const i of items) { if (!out.has(i.group)) out.set(i.group, []); out.get(i.group).push(i); }
  return out;
}

const PRIMARY = ['run', 'build'];

function item(i, hasEditor, cls) {
  const off = i.needsEditor && !hasEditor;
  return `<button class="item ${cls}${off ? ' off' : ''}" data-id="${esc(i.id)}" data-cmd="${esc(i.command)}"${off ? ' disabled title="Open a .byt file first"' : ''}>`
    + `${icon(i.icon)}<span class="lbl">${esc(i.label)}</span>${i.hint ? `<kbd>${esc(i.hint)}</kbd>` : ''}</button>`;
}

function buttons(hasEditor) {
  const primary = MENU.filter((i) => PRIMARY.includes(i.id));
  let html = `<div class="primary">${primary.map((i, n) => item(i, hasEditor, n === 0 ? 'btn-primary' : 'btn-secondary')).join('')}</div>`;
  for (const [group, items] of groups(MENU.filter((i) => !PRIMARY.includes(i.id)))) {
    html += `<section class="group"><h2>${esc(group)}</h2><div class="list cols">${items.map((i) => item(i, hasEditor, 'row-item')).join('')}</div></section>`;
  }
  return html;
}

const ibeam = (stroke, halo) => `url("data:image/svg+xml,${encodeURIComponent(`<svg xmlns="http://www.w3.org/2000/svg" width="20" height="28" viewBox="0 0 16 24" fill="none" stroke-linecap="round"><path d="M4.5 2.5h7M8 2.5v19M4.5 21.5h7" stroke="${halo}" stroke-width="4.5"/><path d="M4.5 2.5h7M8 2.5v19M4.5 21.5h7" stroke="${stroke}" stroke-width="2"/></svg>`)}") 8 12, default`;

const css = () => `
*{box-sizing:border-box}
html,body{margin:0}
body.vscode-light,body.vscode-high-contrast-light{color-scheme:light}body.vscode-dark,body.vscode-high-contrast{color-scheme:dark}
body{padding:16px;font:14px/1.45 var(--vscode-font-family,system-ui,sans-serif);color:var(--vscode-foreground);background:var(--vscode-editor-background,transparent)}
.wrap{max-width:760px;margin:0 auto}
header{display:flex;align-items:baseline;justify-content:space-between;gap:12px;padding-bottom:12px;margin-bottom:12px;border-bottom:1px solid var(--vscode-widget-border,var(--vscode-panel-border,rgba(128,128,128,.25)))}
h1{margin:0;font-size:15px;font-weight:600;letter-spacing:.01em}
.tag{margin:2px 0 0;color:var(--vscode-descriptionForeground)}
h2{margin:0 0 4px;padding:0 8px;font-size:11px;font-weight:600;letter-spacing:.08em;text-transform:uppercase;color:var(--vscode-descriptionForeground)}
.group{margin-top:16px}
.status{display:grid;grid-template-columns:auto 1fr;gap:4px 14px;margin:0 0 14px;padding:10px 12px;border:1px solid var(--vscode-widget-border,var(--vscode-panel-border,rgba(128,128,128,.25)));border-radius:4px;background:var(--vscode-sideBar-background,transparent)}
.status dt{color:var(--vscode-descriptionForeground)}
.status dd{margin:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.dot{display:inline-block;width:7px;height:7px;border-radius:50%;margin-right:6px;background:var(--vscode-descriptionForeground)}
.dot.ok{background:var(--vscode-testing-iconPassed,#3fb950)}.dot.bad{background:var(--vscode-errorForeground,#f85149)}.dot.warn{background:var(--vscode-editorWarning-foreground,#d29922)}
.pathrow{display:flex;align-items:center;gap:8px}.pathrow .path{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;font-family:var(--vscode-editor-font-family,monospace);font-size:12px}
.swatches{display:flex;gap:4px;align-items:center}.sw{width:12px;height:12px;border-radius:2px;border:1px solid rgba(128,128,128,.35)}
.toolbar{display:flex;gap:8px;align-items:center;margin-bottom:14px}
input{flex:1;min-width:0;height:26px;padding:0 8px;color:var(--vscode-input-foreground);background:var(--vscode-input-background);border:1px solid var(--vscode-input-border,transparent);border-radius:2px;font:inherit}
input{cursor:${ibeam('#1b1b1b', '#ffffff')};caret-color:var(--vscode-editorCursor-foreground,currentColor)}
body.vscode-dark input,body.vscode-high-contrast:not(.vscode-high-contrast-light) input{cursor:${ibeam('#ffffff', '#1b1b1b')}}
input:focus{outline:1px solid var(--vscode-focusBorder);outline-offset:-1px}
input::placeholder{color:var(--vscode-input-placeholderForeground)}
button{font:inherit;color:inherit;cursor:pointer}
button:focus-visible{outline:1px solid var(--vscode-focusBorder);outline-offset:-1px}
.item{display:flex;align-items:center;gap:10px;width:100%;text-align:left;border:0;background:none}
.item .lbl{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.item.off,.item:disabled{opacity:.45;cursor:default}
.ico{flex:none;color:var(--vscode-icon-foreground,currentColor)}
kbd{font:11px var(--vscode-editor-font-family,monospace);color:var(--vscode-descriptionForeground);padding:1px 5px;border:1px solid var(--vscode-widget-border,rgba(128,128,128,.3));border-radius:3px;background:var(--vscode-keybindingLabel-background,transparent)}
.primary{display:flex;flex-direction:column;gap:8px}
.primary .item{width:100%}
.btn-primary,.btn-secondary{justify-content:flex-start;padding:9px 14px;min-height:36px;border-radius:2px;width:auto;border:1px solid transparent}
.btn-primary{color:var(--vscode-button-foreground);background:var(--vscode-button-background)}
.btn-primary .ico{color:inherit}
.btn-primary:hover:not(:disabled){background:var(--vscode-button-hoverBackground)}
.btn-secondary{color:var(--vscode-button-secondaryForeground);background:var(--vscode-button-secondaryBackground)}
.btn-secondary:hover:not(:disabled){background:var(--vscode-button-secondaryHoverBackground)}
.btn-primary kbd,.btn-secondary kbd{color:inherit;opacity:.8;border-color:currentColor}
.list{display:flex;flex-direction:column}
.row-item{padding:5px 8px;border-radius:3px}
.row-item:hover:not(:disabled){background:var(--vscode-list-hoverBackground)}
.link{width:auto;flex:none;padding:3px 8px;border:1px solid var(--vscode-button-secondaryBackground,rgba(128,128,128,.4));border-radius:2px;background:none;color:var(--vscode-foreground)}
.link:hover{background:var(--vscode-toolbar-hoverBackground)}
.toggle{position:relative;display:flex;align-items:center;gap:10px;padding:5px 8px;border-radius:3px;cursor:pointer}
.toggle:hover{background:var(--vscode-list-hoverBackground)}
.toggle input{position:absolute;opacity:0;width:0;height:0;min-width:0;padding:0;border:0;flex:none}
.toggle .track{flex:none;position:relative;width:30px;height:16px;border-radius:8px;background:var(--vscode-input-background);border:1px solid var(--vscode-widget-border,rgba(128,128,128,.5));transition:background .12s}
.toggle .track::after{content:"";position:absolute;top:2px;left:2px;width:10px;height:10px;border-radius:50%;background:var(--vscode-descriptionForeground);transition:transform .12s,background .12s}
.toggle input:checked + .track{background:var(--vscode-button-background);border-color:var(--vscode-button-background)}
.toggle input:checked + .track::after{transform:translateX(14px);background:var(--vscode-button-foreground)}
.toggle input:focus-visible + .track{outline:1px solid var(--vscode-focusBorder);outline-offset:2px}
.empty{display:none;padding:12px 8px;color:var(--vscode-descriptionForeground)}
@media (min-width:600px){.list.cols{display:grid;grid-template-columns:1fr 1fr;column-gap:12px}}
`;

const script = (nonce) => `<script nonce="${nonce}">
const vs = acquireVsCodeApi();
document.addEventListener('click', (e) => {
  const b = e.target.closest('[data-cmd]');
  if (b && !b.disabled) vs.postMessage({ type: 'run', command: b.dataset.cmd });
  const p = e.target.closest('[data-act]');
  if (p) vs.postMessage({ type: p.dataset.act });
});
document.addEventListener('change', (e) => {
  const t = e.target.closest('[data-setting]');
  if (t) vs.postMessage({ type: 'setting', key: t.dataset.setting, value: t.checked });
});
const q = document.getElementById('q');
if (q) q.addEventListener('input', () => {
  const s = q.value.trim().toLowerCase();
  let shown = 0;
  document.querySelectorAll('.item').forEach((b) => { const on = !s || b.textContent.toLowerCase().includes(s); b.style.display = on ? '' : 'none'; if (on) shown++; });
  document.querySelectorAll('.group').forEach((g) => { g.style.display = [...g.querySelectorAll('.item')].some((b) => b.style.display !== 'none') ? '' : 'none'; });
  document.querySelector('.primary').style.display = [...document.querySelectorAll('.primary .item')].some((b) => b.style.display !== 'none') ? '' : 'none';
  document.getElementById('none').style.display = shown ? 'none' : 'block';
});
</script>`;

function page({ nonce, cspSource, body }) {
  return `<!DOCTYPE html><html lang="en"><head><meta charset="UTF-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'nonce-${nonce}' ${cspSource}; img-src data:; script-src 'nonce-${nonce}';">
<meta name="viewport" content="width=device-width, initial-scale=1"><style nonce="${nonce}">${css()}</style></head>
<body><div class="wrap">${body}</div>${script(nonce)}</body></html>`;
}

const toggle = (key, on, label, tip) => `<label class="toggle" title="${esc(tip)}"><input type="checkbox" data-setting="${esc(key)}"${on ? ' checked' : ''}><span class="track"></span><span class="lbl">${esc(label)}</span></label>`;
const prefsHtml = (p) => (p ? `<section class="group"><h2>Preferences</h2><div class="list">${toggle('menu.suggest', p.suggest, 'Remind me about this panel', 'Occasional tip while the panel is closed')}${toggle('menu.openOnFileOpen', p.auto, 'Open automatically with .byt files', 'Open when a .byt file is active, close for other files')}</div></section>` : '');
const row = (k, v) => `<dt>${esc(k)}</dt><dd>${v}</dd>`;
const compilerRow = (p) => row('Compiler', `<span class="pathrow"><span class="path" title="${esc(p)}">${esc(p)}</span><button class="item link" data-cmd="bytevite.setCompilerPath" title="Change compiler path">Change</button></span>`);

/** The floating menu panel. */
function menuHtml({ nonce, cspSource, hasEditor, file, compiler, diag, diagState, build, prefs }) {
  const body = `<header><div><h1>${esc(TEXT.menuTitle)}</h1><p class="tag">${esc(TEXT.menuTagline)}</p></div></header>
<dl class="status">${file ? row('File', esc(file)) : ''}${diag ? row('Problems', `<span class="dot ${diagState}"></span>${esc(diag)}`) : ''}${build ? row('Last build', `<span class="dot ${build.state}"></span>${esc(build.text)}`) : ''}${compilerRow(compiler || 'bytevite')}</dl>
<div class="toolbar"><input id="q" placeholder="Search actions" aria-label="Search actions"><button class="item link" data-act="popout" title="Move this panel into its own window">${icon('window')}<span class="lbl">Pop out</span></button></div>
${buttons(hasEditor)}<p class="empty" id="none">No matching actions.</p>${prefsHtml(prefs)}`;
  return page({ nonce, cspSource, body });
}

/** The Home sidebar: palette preview, compiler status, quick actions. */
function homeHtml({ nonce, cspSource, hasEditor, palette, colors, compiler, diag, build, prefs }) {
  const sw = ['declKeyword', 'controlKeyword', 'userType', 'function', 'call', 'string', 'number', 'comment']
    .map((k) => `<span class="sw" title="${esc(k)}" style="background:${esc(colors[k] || '#888')}"></span>`).join('');
  const state = !diag ? '' : diag === 'no problems' ? 'ok' : /^0 error/.test(diag) ? 'warn' : 'bad';
  const body = `<header><div><h1>${esc(TEXT.menuTitle)}</h1><p class="tag">${esc(TEXT.menuTagline)}</p></div></header>
<dl class="status">${row('Palette', `${esc(palette)}`)}${row('Colors', `<span class="swatches">${sw}</span>`)}${compilerRow(compiler)}${build ? row('Last build', `<span class="dot ${build.state}"></span>${esc(build.text)}`) : ''}${diag ? row('This file', `<span class="dot ${state}"></span>${esc(diag)}`) : ''}</dl>
<div class="toolbar"><button class="item link" data-act="panel">${icon('window')}<span class="lbl">Open floating menu</span></button></div>
${buttons(hasEditor)}${prefsHtml(prefs)}`;
  return page({ nonce, cspSource, body });
}

module.exports = { menuHtml, homeHtml, esc, buttons };
