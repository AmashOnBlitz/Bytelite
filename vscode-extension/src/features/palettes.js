'use strict';
/** Vibrant color palettes. Pure data + helpers, no VS Code dependency (so themes can be generated from it). */

const CATEGORIES = [
  { id: 'declKeyword', label: 'Declaration keywords (let var fn struct class native)', scopes: ['storage.type.let.byt', 'storage.type.var.byt', 'storage.type.function.byt', 'storage.type.struct.byt', 'storage.type.class.byt', 'storage.modifier.native.byt', 'storage.modifier.operator.byt', 'storage.modifier.private.byt'], semantic: ['declKeyword'] },
  { id: 'controlKeyword', label: 'Control flow (if else for while in break continue return)', scopes: ['keyword.control.conditional.byt', 'keyword.control.loop.byt', 'keyword.control.flow.return.byt'], semantic: ['controlKeyword'] },
  { id: 'importKeyword', label: 'import keyword', scopes: ['keyword.control.import.byt'], semantic: ['importKeyword'] },
  { id: 'logicalWord', label: 'Logical words (and or not)', scopes: ['keyword.operator.logical.word.byt'], semantic: ['logicalKeyword'] },
  { id: 'castKeyword', label: 'Cast keyword (as)', scopes: ['keyword.operator.cast.byt'], semantic: ['castKeyword'] },
  { id: 'primitiveType', label: 'Built-in types (Int Float Bool String Void)', scopes: ['support.type.primitive.byt'], semantic: ['type:defaultLibrary'] },
  { id: 'userType', label: 'Your types (struct / class names)', scopes: ['entity.name.type.byt', 'entity.name.type.struct.byt', 'entity.name.type.class.byt'], semantic: ['class', 'struct', 'type'] },
  { id: 'function', label: 'Function names (declarations)', scopes: ['entity.name.function.byt', 'entity.name.function.operator.byt'], semantic: ['function.declaration', 'method.declaration'] },
  { id: 'call', label: 'Function calls', scopes: ['entity.name.function.call.byt', 'entity.name.function.member.byt', 'entity.name.type.constructor.byt'], semantic: ['function', 'method'] },
  { id: 'libraryFunction', label: 'Standard-library functions', scopes: [], semantic: ['function:defaultLibrary', 'method:defaultLibrary'] },
  { id: 'variable', label: 'Variables', scopes: ['variable.other.readwrite.byt'], semantic: ['variable'] },
  { id: 'constantVariable', label: 'Immutable (let) variables', scopes: ['variable.other.constant.byt'], semantic: ['variable.readonly'] },
  { id: 'parameter', label: 'Parameters', scopes: [], semantic: ['parameter'] },
  { id: 'property', label: 'Fields / properties', scopes: ['variable.other.property.byt'], semantic: ['property'] },
  { id: 'selfKeyword', label: 'self', scopes: ['variable.language.self.byt'], semantic: ['selfKeyword'] },
  { id: 'namespace', label: 'Library names (math, random)', scopes: [], semantic: ['namespace'] },
  { id: 'number', label: 'Numbers', scopes: ['constant.numeric.integer.byt', 'constant.numeric.float.byt'], semantic: [] },
  { id: 'string', label: 'Strings', scopes: ['string.quoted.double.byt', 'string.quoted.double.import.byt'], semantic: [] },
  { id: 'escape', label: 'Escape sequences', scopes: ['constant.character.escape.byt'], semantic: [] },
  { id: 'interpolationText', label: 'Code inside string interpolation ${ ... }', scopes: ['meta.embedded.interpolation.byt'], semantic: [] },
  { id: 'interpolation', label: 'String interpolation delimiters ${ }', scopes: ['punctuation.section.interpolation.begin.byt', 'punctuation.section.interpolation.end.byt'], semantic: [] },
  { id: 'boolean', label: 'true / false', scopes: ['constant.language.boolean.byt'], semantic: [] },
  { id: 'mathConstant', label: 'Math constants (pi, tau, e ...)', scopes: ['support.constant.math.byt'], semantic: ['variable.readonly.defaultLibrary', 'variable:defaultLibrary'] },
  { id: 'operator', label: 'Operators (+ - * / == -> .. ?)', scopes: ['keyword.operator.arithmetic.byt', 'keyword.operator.comparison.byt', 'keyword.operator.assignment.byt', 'keyword.operator.assignment.compound.byt', 'keyword.operator.increment.byt', 'keyword.operator.arrow.byt', 'keyword.operator.range.byt', 'keyword.operator.ternary.byt'], semantic: [] },
  { id: 'punctuation', label: 'Punctuation', scopes: ['punctuation.separator.type.byt', 'punctuation.separator.comma.byt', 'punctuation.terminator.statement.byt', 'punctuation.accessor.byt', 'punctuation.section.bracket.byt', 'punctuation.section.paren.byt', 'punctuation.section.brace.byt'], semantic: [] },
  { id: 'comment', label: 'Comments', scopes: ['comment.line.double-slash.byt', 'comment.block.byt'], semantic: [], italic: true },
  { id: 'invalid', label: 'Invalid / deprecated syntax', scopes: ['invalid.illegal.operator.byt', 'invalid.illegal.escape.byt', 'invalid.illegal.number.byt', 'invalid.deprecated.type.byt'], semantic: [] },
];

const PALETTES = {
  neon: {
    label: 'Neon', description: 'Electric pink, cyan and lime on a dark canvas.',
    dark: { interpolationText: '#FFB3EC', declKeyword: '#C792FF', controlKeyword: '#FF5C9E', importKeyword: '#FFD23F', logicalWord: '#FF7AC6', castKeyword: '#FF9F43', primitiveType: '#2DE2E6', userType: '#FFD166', function: '#4DFFA8', call: '#5CB8FF', libraryFunction: '#7AD7FF', variable: '#E6EDFF', constantVariable: '#FFE08A', parameter: '#FF9F6E', property: '#9BE9FF', selfKeyword: '#FF6B6B', namespace: '#B8F27C', number: '#FF9E5E', string: '#8CF57E', escape: '#00E5FF', interpolation: '#FF4DDB', boolean: '#FF8A5C', mathConstant: '#FFB86C', operator: '#7DF9FF', punctuation: '#8892B8', comment: '#8E86C9', invalid: '#FF3860' },
  },
  aurora: {
    label: 'Aurora', description: 'Northern-lights greens, teals and violets.',
    dark: { interpolationText: '#F5C2FF', declKeyword: '#B48EFF', controlKeyword: '#5EEAD4', importKeyword: '#FDE68A', logicalWord: '#F0ABFC', castKeyword: '#FBBF24', primitiveType: '#34D399', userType: '#FCD34D', function: '#6EE7B7', call: '#67E8F9', libraryFunction: '#93C5FD', variable: '#E2F3FF', constantVariable: '#FDE68A', parameter: '#FDA4AF', property: '#A5F3FC', selfKeyword: '#FB7185', namespace: '#A7F3D0', number: '#FDBA74', string: '#86EFAC', escape: '#22D3EE', interpolation: '#E879F9', boolean: '#FB923C', mathConstant: '#FCD34D', operator: '#5EEAD4', punctuation: '#7C8DB5', comment: '#7E94B8', invalid: '#F43F5E' },
  },
  sunset: {
    label: 'Sunset', description: 'Hot oranges, magentas and golden yellows.',
    dark: { interpolationText: '#FFC2E0', declKeyword: '#FF6EC7', controlKeyword: '#FF7A45', importKeyword: '#FFD700', logicalWord: '#FF9ACD', castKeyword: '#FFB347', primitiveType: '#FFD93D', userType: '#FF8FAB', function: '#FFC857', call: '#FF9F68', libraryFunction: '#FFBE98', variable: '#FFF1E6', constantVariable: '#FFE29A', parameter: '#FF8C94', property: '#FFC6A5', selfKeyword: '#FF5D73', namespace: '#FFD6A5', number: '#FFE066', string: '#C8F26B', escape: '#FFF176', interpolation: '#FF4FA3', boolean: '#FF9F1C', mathConstant: '#FFD166', operator: '#FF8FB1', punctuation: '#B88AA0', comment: '#A58AA5', invalid: '#FF2E63' },
  },
  ocean: {
    label: 'Ocean', description: 'Deep-sea blues, aquas and coral accents.',
    dark: { interpolationText: '#D1BFFF', declKeyword: '#82AAFF', controlKeyword: '#4FC3F7', importKeyword: '#FFD580', logicalWord: '#9AA8FF', castKeyword: '#FFAB91', primitiveType: '#26E6D3', userType: '#FFE082', function: '#80F0C0', call: '#64B5F6', libraryFunction: '#90CAF9', variable: '#DDEBFF', constantVariable: '#FFE9A8', parameter: '#FF9E80', property: '#80DEEA', selfKeyword: '#FF7597', namespace: '#A5F3E4', number: '#FFAB91', string: '#9CF29C', escape: '#18FFFF', interpolation: '#B388FF', boolean: '#FF8A65', mathConstant: '#FFCC80', operator: '#4DD0E1', punctuation: '#6F8DB5', comment: '#6C8FB8', invalid: '#FF5252' },
  },
  midnight: {
    label: 'Midnight', description: 'Refined deep-navy night palette with soft, balanced colors.',
    dark: { interpolationText: '#F3B8E6', declKeyword: '#B392F0', controlKeyword: '#F78FB3', importKeyword: '#F9D56E', logicalWord: '#E58FDC', castKeyword: '#F4A261', primitiveType: '#4CC9F0', userType: '#F9D56E', function: '#7EE0A5', call: '#7AA2F7', libraryFunction: '#8CC8FF', variable: '#CBD5F5', constantVariable: '#F5D79A', parameter: '#F4A58A', property: '#8BD3E6', selfKeyword: '#FF7B8B', namespace: '#A6E3A1', number: '#F4A261', string: '#9ECE6A', escape: '#2AC3DE', interpolation: '#FF79C6', boolean: '#FF9E64', mathConstant: '#E0AF68', operator: '#89DDFF', punctuation: '#6B7AA8', comment: '#5C6A94', invalid: '#F7768E' },
    light: { interpolationText: '#7A2E64', declKeyword: '#7A4FB3', controlKeyword: '#B8436F', importKeyword: '#9A6A00', logicalWord: '#A0489A', castKeyword: '#B35C1E', primitiveType: '#0A7C99', userType: '#946200', function: '#1E7F4F', call: '#2F5FC4', libraryFunction: '#2A6FA8', variable: '#2B3245', constantVariable: '#8A5A00', parameter: '#B0572F', property: '#1F7A8C', selfKeyword: '#C0394D', namespace: '#3F7F2E', number: '#B5541C', string: '#3F7D2F', escape: '#0E8A9E', interpolation: '#B0306E', boolean: '#C0561F', mathConstant: '#8F5E10', operator: '#3C6E8F', punctuation: '#7A8196', comment: '#8A8F9E', invalid: '#C8283F' },
  },
  candy: {
    label: 'Candy', description: 'Playful bubblegum pinks, minty greens and sky blues.',
    dark: { interpolationText: '#FFC2EC', declKeyword: '#E0A3FF', controlKeyword: '#FF6FB5', importKeyword: '#FFE66D', logicalWord: '#FF9EDC', castKeyword: '#FFB86B', primitiveType: '#6BF2E5', userType: '#FFF08A', function: '#8DF7B5', call: '#7CC4FF', libraryFunction: '#A6D8FF', variable: '#FFF0FA', constantVariable: '#FFE98F', parameter: '#FFA3A3', property: '#B5F2FF', selfKeyword: '#FF7B9C', namespace: '#C2F7A6', number: '#FFAA7A', string: '#A5F78A', escape: '#5CF2FF', interpolation: '#FF59C8', boolean: '#FF9966', mathConstant: '#FFC38A', operator: '#8FE9FF', punctuation: '#B79AC9', comment: '#B49BD6', invalid: '#FF4D6D' },
  },
};

const clamp = (n) => Math.max(0, Math.min(255, Math.round(n)));
function hexToRgb(h) { const x = h.replace('#', ''); return [parseInt(x.slice(0, 2), 16), parseInt(x.slice(2, 4), 16), parseInt(x.slice(4, 6), 16)]; }
function rgbToHex([r, g, b]) { return '#' + [r, g, b].map((v) => clamp(v).toString(16).padStart(2, '0')).join('').toUpperCase(); }
/** Darken a neon color so it stays vibrant but readable on a light background. */
function forLight(hex) {
  const [r, g, b] = hexToRgb(hex);
  const max = Math.max(r, g, b);
  // scale brightness down, then push channels apart to keep saturation
  const f = 0.62;
  const mean = (r + g + b) / 3;
  const sat = 1.25;
  return rgbToHex([r, g, b].map((c) => (mean + (c - mean) * sat) * f + (max > 230 ? 0 : 0)));
}

function resolvePalette(id, kind /* 'dark' | 'light' */, overrides) {
  const p = PALETTES[id] || PALETTES.neon;
  const base = {};
  for (const c of CATEGORIES) base[c.id] = kind === 'light' ? (p.light ? p.light[c.id] : forLight(p.dark[c.id])) : p.dark[c.id];
  if (kind === 'light' && !p.light) { base.comment = '#7A6FB0'; base.punctuation = '#6B7391'; base.variable = '#1F2A44'; }
  return Object.assign(base, overrides || {});
}

function textMateRules(colors) {
  const rules = [];
  for (const c of CATEGORIES) {
    if (!c.scopes.length || !colors[c.id]) continue;
    rules.push({ name: `bytevite-managed:${c.id}`, scope: c.scopes, settings: { foreground: colors[c.id], ...(c.italic ? { fontStyle: 'italic' } : {}) } });
  }
  // a few deliberate font styles that make the colors easier to read
  rules.push({ name: 'bytevite-managed:style', scope: ['invalid.deprecated.type.byt'], settings: { foreground: colors.invalid, fontStyle: 'underline strikethrough' } });
  rules.push({ name: 'bytevite-managed:style-interp', scope: ['punctuation.section.interpolation.begin.byt', 'punctuation.section.interpolation.end.byt'], settings: { foreground: colors.interpolation, fontStyle: 'bold' } });
  rules.push({ name: 'bytevite-managed:style-self', scope: ['variable.language.self.byt'], settings: { foreground: colors.selfKeyword, fontStyle: 'italic' } });
  return rules;
}

function semanticRules(colors) {
  const rules = {};
  for (const c of CATEGORIES) {
    for (const s of c.semantic) rules[s] = { foreground: colors[c.id], ...(c.italic ? { italic: true } : {}) };
  }
  rules['parameter'] = { foreground: colors.parameter, italic: true };
  rules['selfKeyword'] = { foreground: colors.selfKeyword, italic: true, bold: true };
  rules['controlKeyword'] = { foreground: colors.controlKeyword, bold: true };
  rules['variable.readonly'] = { foreground: colors.constantVariable };
  return rules;
}

module.exports = { CATEGORIES, PALETTES, resolvePalette, textMateRules, semanticRules, forLight };
