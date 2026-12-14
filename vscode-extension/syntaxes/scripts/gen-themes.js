'use strict';
const fs = require('fs'), path = require('path');
const { resolvePalette, textMateRules, semanticRules } = require('../src/features/palettes');

function theme(name, kind, c) {
  const dark = kind === 'dark';
  const accent = dark ? '#FF5C9E' : '#D6247A';
  const bg = dark ? '#0F1020' : '#FBF9FF';
  const bg2 = dark ? '#151733' : '#F1ECFB';
  const bg3 = dark ? '#1C1F45' : '#E6DEF7';
  const fg = dark ? '#E6EDFF' : '#1F2A44';
  const dim = dark ? '#6F78A8' : '#7A7FA3';
  return {
    name, type: dark ? 'dark' : 'light',
    semanticHighlighting: true,
    colors: {
      'editor.background': bg, 'editor.foreground': fg,
      'editor.lineHighlightBackground': dark ? '#1A1D40' : '#F0E9FF',
      'editor.selectionBackground': dark ? '#3B2A6B99' : '#CDB8F599',
      'editor.selectionHighlightBackground': dark ? '#3B2A6B55' : '#CDB8F555',
      'editor.wordHighlightBackground': dark ? '#2DE2E633' : '#00A9B433',
      'editor.wordHighlightStrongBackground': dark ? '#FF5C9E33' : '#D6247A33',
      'editor.findMatchBackground': dark ? '#FFD23F66' : '#FFD23FAA',
      'editor.findMatchHighlightBackground': dark ? '#FFD23F33' : '#FFD23F66',
      'editorCursor.foreground': accent,
      'editorLineNumber.foreground': dim, 'editorLineNumber.activeForeground': accent,
      'editorIndentGuide.background1': dark ? '#262A58' : '#E2D8F5', 'editorIndentGuide.activeBackground1': dark ? '#4D5599' : '#B9A5E6',
      'editorBracketMatch.background': dark ? '#FF5C9E33' : '#D6247A22', 'editorBracketMatch.border': accent,
      'editorBracketHighlight.foreground1': c.declKeyword, 'editorBracketHighlight.foreground2': c.primitiveType,
      'editorBracketHighlight.foreground3': c.function, 'editorBracketHighlight.foreground4': c.number,
      'editorBracketHighlight.foreground5': c.controlKeyword, 'editorBracketHighlight.foreground6': c.call,
      'editorError.foreground': dark ? '#FF3860' : '#D0103A', 'editorWarning.foreground': dark ? '#FFC53D' : '#B7791F',
      'editorInfo.foreground': dark ? '#5CB8FF' : '#1F7AE0', 'editorHint.foreground': dark ? '#4DFFA8' : '#0F9D6C',
      'editorInlayHint.foreground': dark ? '#8E86C9' : '#7A6FB0', 'editorInlayHint.background': dark ? '#2A2160AA' : '#E6DEF7AA',
      'editorGutter.addedBackground': c.function, 'editorGutter.modifiedBackground': c.call, 'editorGutter.deletedBackground': c.invalid,
      'activityBar.background': dark ? '#0B0C19' : '#F1ECFB', 'activityBar.foreground': accent, 'activityBar.inactiveForeground': dim,
      'activityBarBadge.background': accent, 'activityBarBadge.foreground': '#FFFFFF',
      'sideBar.background': dark ? '#0C0D1C' : '#F5F1FD', 'sideBar.foreground': dark ? '#C5CBF0' : '#3B4366',
      'sideBarTitle.foreground': accent, 'sideBarSectionHeader.background': bg2,
      'list.activeSelectionBackground': dark ? '#2B2468' : '#DCCFF7', 'list.activeSelectionForeground': dark ? '#FFFFFF' : '#1F2A44',
      'list.hoverBackground': bg3, 'list.highlightForeground': accent,
      'tab.activeBackground': bg, 'tab.inactiveBackground': dark ? '#0B0C19' : '#EFE8FB', 'tab.activeBorderTop': accent,
      'tab.activeForeground': dark ? '#FFFFFF' : '#1F2A44', 'tab.inactiveForeground': dim,
      'editorGroupHeader.tabsBackground': dark ? '#0B0C19' : '#EFE8FB',
      'titleBar.activeBackground': dark ? '#0B0C19' : '#EFE8FB', 'titleBar.activeForeground': dark ? '#C5CBF0' : '#3B4366',
      'statusBar.background': dark ? '#7A1FA2' : '#8E3FCB', 'statusBar.foreground': '#FFFFFF',
      'statusBar.noFolderBackground': dark ? '#3B1F6B' : '#8E3FCB', 'statusBarItem.hoverBackground': '#FF5C9E55',
      'button.background': accent, 'button.foreground': '#FFFFFF', 'button.hoverBackground': dark ? '#FF7AB3' : '#E8408F',
      'focusBorder': accent, 'progressBar.background': accent, 'badge.background': accent, 'badge.foreground': '#FFFFFF',
      'textLink.foreground': c.call, 'textLink.activeForeground': c.primitiveType,
      'panel.background': dark ? '#0C0D1C' : '#F5F1FD', 'panelTitle.activeBorder': accent, 'panelTitle.activeForeground': dark ? '#FFFFFF' : '#1F2A44',
      'input.background': bg2, 'input.border': dark ? '#2B2F66' : '#CDBFEA', 'dropdown.background': bg2,
      'editorSuggestWidget.background': dark ? '#12142E' : '#FFFFFF', 'editorSuggestWidget.selectedBackground': dark ? '#2B2468' : '#E9DEFB',
      'editorSuggestWidget.highlightForeground': accent, 'editorSuggestWidget.border': dark ? '#3A2F7A' : '#CDBFEA',
      'editorHoverWidget.background': dark ? '#12142E' : '#FFFFFF', 'editorHoverWidget.border': dark ? '#3A2F7A' : '#CDBFEA',
      'peekViewEditor.background': bg2, 'peekViewResult.background': dark ? '#0C0D1C' : '#F5F1FD', 'peekViewTitle.background': bg3,
      'terminal.ansiGreen': c.function, 'terminal.ansiCyan': c.primitiveType, 'terminal.ansiMagenta': c.declKeyword,
      'terminal.ansiYellow': c.userType, 'terminal.ansiRed': c.invalid, 'terminal.ansiBlue': c.call,
    },
    tokenColors: [
      { scope: ['comment', 'punctuation.definition.comment'], settings: { foreground: c.comment, fontStyle: 'italic' } },
      { scope: ['string', 'string.quoted'], settings: { foreground: c.string } },
      { scope: ['constant.numeric'], settings: { foreground: c.number } },
      { scope: ['keyword'], settings: { foreground: c.controlKeyword } },
      { scope: ['storage'], settings: { foreground: c.declKeyword } },
      { scope: ['entity.name.function'], settings: { foreground: c.call } },
      { scope: ['entity.name.type'], settings: { foreground: c.userType } },
      { scope: ['variable'], settings: { foreground: c.variable } },
      { scope: ['invalid'], settings: { foreground: c.invalid } },
      ...textMateRules(c).map(({ name, scope, settings }) => ({ name, scope, settings })),
    ],
    semanticTokenColors: semanticRules(c),
  };
}

const outDir = path.join(__dirname, '..', 'themes');
fs.mkdirSync(outDir, { recursive: true });
fs.writeFileSync(path.join(outDir, 'bytelite-neon-color-theme.json'), JSON.stringify(theme('ByteLite Neon', 'dark', resolvePalette('neon', 'dark')), null, 2));
fs.writeFileSync(path.join(outDir, 'bytelite-daylight-color-theme.json'), JSON.stringify(theme('ByteLite Daylight', 'light', resolvePalette('neon', 'light')), null, 2));

// Midnight: same structure as Neon, re-skinned with a calmer navy chrome and a soft blue accent.
const night = theme('ByteLite Midnight', 'dark', resolvePalette('midnight', 'dark'));
const swap = { '#0F1020': '#0B1020', '#151733': '#10172B', '#1C1F45': '#18213D', '#0B0C19': '#080C18', '#0C0D1C': '#0A0F1E', '#FF5C9E': '#7AA2F7',
  '#1A1D40': '#121A33', '#2B2468': '#1E2F5E', '#7A1FA2': '#1F3A8A', '#3B1F6B': '#1B2A55', '#262A58': '#1D2647', '#4D5599': '#3A4A82', '#FF7AB3': '#9DBBFF', '#12142E': '#0E1630' };
for (const k of Object.keys(night.colors)) {
  const v = night.colors[k];
  if (typeof v === 'string') night.colors[k] = v.replace(/#[0-9A-Fa-f]{6}/g, (m) => swap[m.toUpperCase()] || m);
}
night.colors['editor.selectionBackground'] = '#2A3F7A99';
night.colors['editor.lineHighlightBackground'] = '#121A33';
fs.writeFileSync(path.join(outDir, 'bytelite-midnight-color-theme.json'), JSON.stringify(night, null, 2));

// Paper: a calm, low-contrast-glare light theme (warm off-white, muted ink colors, soft blue accent).
const paper = theme('ByteLite Paper', 'light', resolvePalette('midnight', 'light'));
const pmap = { D6247A: '3F6FD0', FBF9FF: 'F8F6F1', F1ECFB: 'EEEBE4', E6DEF7: 'E3DFD6', F0E9FF: 'F0EDE6', CDB8F5: 'BFD0F2', EFE8FB: 'EEEBE4', F5F1FD: 'F3F0EA',
  '8E3FCB': '3F6FD0', E8408F: '5584E6', DCCFF7: 'D6E0F7', E9DEFB: 'E0E8F8', CDBFEA: 'D8D3C8', E2D8F5: 'E6E2D8', B9A5E6: 'C4BFB2', '7A6FB0': '8A9099', '7A7FA3': '8A8F9E', '1F2A44': '2B3245' };
for (const k of Object.keys(paper.colors)) {
  const v = paper.colors[k];
  if (typeof v === 'string') paper.colors[k] = v.replace(/#([0-9A-Fa-f]{6})/g, (m, h) => (pmap[h.toUpperCase()] ? '#' + pmap[h.toUpperCase()] : m));
}
fs.writeFileSync(path.join(outDir, 'bytelite-paper-color-theme.json'), JSON.stringify(paper, null, 2));
console.log('themes generated');
