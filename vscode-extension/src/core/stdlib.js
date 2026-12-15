'use strict';
/**
 * Everything the editor knows about the Bytevite standard library, mirrored from
 * src/stdlib/{prelude,maths,random}. Signatures are written like the language writes them.
 */

function parseSig(s) {
  const m = /^\((.*)\)\s*->\s*(.+)$/.exec(s.trim());
  if (!m) throw new Error('bad signature ' + s);
  const params = m[1].trim() === '' ? [] : m[1].split(',').map((p) => {
    const [name, type] = p.split(':').map((x) => x.trim());
    return { name, type };
  });
  return { params, ret: m[2].trim() };
}

function fn(library, name, doc, ...sigs) {
  return { kind: 'function', library, name, doc, sigs: sigs.map(parseSig) };
}
function constant(library, name, doc, value) {
  return { kind: 'constant', library, name, type: 'Float', doc, value };
}

const prelude = {
  name: 'prelude', auto: true, icon: 'symbol-event',
  doc: 'Always available. Printing, reading input, conversions. You never need to import it.',
  functions: [
    fn('prelude', 'print', 'Prints a value followed by a newline. Call `print()` with no argument for a blank line. For your own `struct`/`class` types it calls `toString(x)` if you define one. Accepts nullable values too (prints "null" when the value is null).',
      '(value: Int) -> Void', '(value: Float) -> Void', '(value: Bool) -> Void', '(value: String) -> Void',
      '(value: Int?) -> Void', '(value: Float?) -> Void', '(value: Bool?) -> Void', '(value: String?) -> Void',
      '() -> Void'),
    fn('prelude', 'write', 'Prints a value **without** a trailing newline. Accepts nullable values too.',
      '(value: Int) -> Void', '(value: Float) -> Void', '(value: Bool) -> Void', '(value: String) -> Void',
      '(value: Int?) -> Void', '(value: Float?) -> Void', '(value: Bool?) -> Void', '(value: String?) -> Void'),
    fn('prelude', 'ask', 'Reads a line of text from the keyboard. The optional prompt is printed first.',
      '() -> String', '(prompt: String) -> String'),
    fn('prelude', 'askInt', 'Reads a whole number from the keyboard.', '() -> Int', '(prompt: String) -> Int'),
    fn('prelude', 'askFloat', 'Reads a decimal number from the keyboard.', '() -> Float', '(prompt: String) -> Float'),
    fn('prelude', 'askBool', 'Reads a yes/no (true/false) answer from the keyboard.', '() -> Bool', '(prompt: String) -> Bool'),
    fn('prelude', 'toString', 'Turns a value into text. `"${x}"` does the same thing inline. Accepts nullable values (returns "null" for null).',
      '(value: Int) -> String', '(value: Float) -> String', '(value: Bool) -> String', '(value: String) -> String',
      '(value: Int?) -> String', '(value: Float?) -> String', '(value: Bool?) -> String', '(value: String?) -> String'),
    fn('prelude', 'parseInt', 'Reads a number out of text. Stops the program with a runtime error if the text is not a whole number.', '(text: String) -> Int'),
    fn('prelude', 'parseFloat', 'Reads a decimal number out of text. Runtime error on failure.', '(text: String) -> Float'),
    fn('prelude', 'parseBool', 'Reads `true`/`false` out of text. Runtime error on failure.', '(text: String) -> Bool'),
  ],
  constants: [], classes: [],
};

const M = 'math';
const mathFns = [];
const m1 = (name, doc) => mathFns.push(fn(M, name, doc, '(x: Float) -> Float'));
m1('sin', 'Sine of `x` (radians).'); m1('cos', 'Cosine of `x` (radians).'); m1('tan', 'Tangent of `x` (radians).');
m1('asin', 'Arc sine, result in radians.'); m1('acos', 'Arc cosine, result in radians.'); m1('atan', 'Arc tangent, result in radians.');
mathFns.push(fn(M, 'atan2', 'Angle (radians) of the point (`x`, `y`), using both signs to pick the quadrant.', '(y: Float, x: Float) -> Float'));
m1('sinh', 'Hyperbolic sine.'); m1('cosh', 'Hyperbolic cosine.'); m1('tanh', 'Hyperbolic tangent.');
m1('asinh', 'Inverse hyperbolic sine.'); m1('acosh', 'Inverse hyperbolic cosine.'); m1('atanh', 'Inverse hyperbolic tangent.');
mathFns.push(fn(M, 'pow', '`base` raised to the power `exponent`.', '(base: Float, exponent: Float) -> Float'));
m1('sqrt', 'Square root of `x`.'); m1('cbrt', 'Cube root of `x`.');
m1('exp', 'e raised to `x`.'); m1('exp2', '2 raised to `x`.'); m1('expm1', '`exp(x) - 1`, accurate for tiny `x`.');
m1('log', 'Natural logarithm.'); m1('log2', 'Base-2 logarithm.'); m1('log10', 'Base-10 logarithm.'); m1('log1p', '`log(1 + x)`, accurate for tiny `x`.');
mathFns.push(fn(M, 'hypot', 'Length of the hypotenuse: `sqrt(x*x + y*y)` without overflow.', '(x: Float, y: Float) -> Float'));
mathFns.push(fn(M, 'hypot3', 'Length of a 3-D vector: `sqrt(x*x + y*y + z*z)`.', '(x: Float, y: Float, z: Float) -> Float'));
m1('ceil', 'Rounds up to the next whole number (still a Float).'); m1('floor', 'Rounds down to the previous whole number (still a Float).');
m1('trunc', 'Cuts off the decimals (rounds toward zero).'); m1('round', 'Rounds to the nearest whole number, halves away from zero.');
m1('nearbyint', 'Rounds to the nearest whole number using the current rounding mode.'); m1('rint', 'Like `nearbyint`.');
mathFns.push(fn(M, 'roundToInt', 'Rounds to the nearest whole number and returns it as an `Int`.', '(x: Float) -> Int'));
mathFns.push(fn(M, 'rintToInt', 'Like `rint`, but returns an `Int`.', '(x: Float) -> Int'));
mathFns.push(fn(M, 'llround', 'Same as `roundToInt`.', '(x: Float) -> Int'));
mathFns.push(fn(M, 'llrint', 'Same as `rintToInt`.', '(x: Float) -> Int'));
m1('fabs', 'Absolute value of a Float.');
mathFns.push(fn(M, 'fmod', 'Floating-point remainder of `x / y`.', '(x: Float, y: Float) -> Float'));
mathFns.push(fn(M, 'remainder', 'IEEE remainder of `x / y`.', '(x: Float, y: Float) -> Float'));
mathFns.push(fn(M, 'fma', 'Fused multiply-add: `x * y + z` with a single rounding.', '(x: Float, y: Float, z: Float) -> Float'));
mathFns.push(fn(M, 'fmin', 'Smaller of two Floats.', '(a: Float, b: Float) -> Float'));
mathFns.push(fn(M, 'fmax', 'Larger of two Floats.', '(a: Float, b: Float) -> Float'));
mathFns.push(fn(M, 'fdim', 'Positive difference: `max(x - y, 0)`.', '(x: Float, y: Float) -> Float'));
mathFns.push(fn(M, 'copysign', 'Magnitude of `x` with the sign of `y`.', '(x: Float, y: Float) -> Float'));
mathFns.push(fn(M, 'nextafter', 'Next representable Float after `from`, heading toward `to`.', '(from: Float, to: Float) -> Float'));
mathFns.push(fn(M, 'ldexp', '`x * 2^exp`.', '(x: Float, exp: Int) -> Float'));
mathFns.push(fn(M, 'scalbn', '`x * 2^n`.', '(x: Float, n: Int) -> Float'));
for (const [n, d] of [['isnan', 'True if `x` is not-a-number.'], ['isinf', 'True if `x` is infinite.'], ['isfinite', 'True if `x` is neither infinite nor NaN.'], ['isnormal', 'True if `x` is a normal (non-zero, non-subnormal) number.'], ['signbit', 'True if the sign bit of `x` is set (negative).']])
  mathFns.push(fn(M, n, d, '(x: Float) -> Bool'));
m1('erf', 'Error function.'); m1('erfc', 'Complementary error function.'); m1('tgamma', 'Gamma function.'); m1('lgamma', 'Natural log of the absolute gamma function.');
mathFns.push(fn(M, 'abs', 'Absolute value.', '(x: Int) -> Int', '(x: Float) -> Float'));
mathFns.push(fn(M, 'gcd', 'Greatest common divisor.', '(a: Int, b: Int) -> Int'));
mathFns.push(fn(M, 'lcm', 'Least common multiple.', '(a: Int, b: Int) -> Int'));
mathFns.push(fn(M, 'factorial', '`n!`. Runtime error on overflow or negative `n`.', '(n: Int) -> Int'));
mathFns.push(fn(M, 'clamp', 'Limits `x` to the range `lo`..`hi`.', '(x: Int, lo: Int, hi: Int) -> Int', '(x: Float, lo: Float, hi: Float) -> Float'));
mathFns.push(fn(M, 'min', 'Smaller of two numbers.', '(a: Int, b: Int) -> Int', '(a: Float, b: Float) -> Float'));
mathFns.push(fn(M, 'max', 'Larger of two numbers.', '(a: Int, b: Int) -> Int', '(a: Float, b: Float) -> Float'));
mathFns.push(fn(M, 'midpoint', 'Number halfway between `a` and `b`.', '(a: Int, b: Int) -> Int', '(a: Float, b: Float) -> Float'));
mathFns.push(fn(M, 'lerp', 'Linear interpolation: `a + (b - a) * t`. `t = 0` gives `a`, `t = 1` gives `b`.', '(a: Float, b: Float, t: Float) -> Float'));
mathFns.push(fn(M, 'deg_to_rad', 'Converts degrees to radians.', '(degrees: Float) -> Float'));
mathFns.push(fn(M, 'rad_to_deg', 'Converts radians to degrees.', '(radians: Float) -> Float'));

const math = {
  name: 'math', auto: false, icon: 'symbol-numeric',
  doc: 'Math functions and constants. Use `import "math";` then call `sqrt(2.0)` or qualified `math.sqrt(2.0)`.',
  functions: mathFns,
  constants: [
    constant(M, 'pi', 'The circle constant π.', '3.14159265358979323846'),
    constant(M, 'e', "Euler's number.", '2.71828182845904523536'),
    constant(M, 'tau', '2π, one full turn in radians.', '6.28318530717958647692'),
    constant(M, 'phi', 'The golden ratio.', '1.61803398874989484820'),
    constant(M, 'sqrt2', '√2.', '1.41421356237309504880'),
    constant(M, 'sqrt3', '√3.', '1.73205080756887729353'),
    constant(M, 'inv_sqrt3', '1/√3.', '0.57735026918962576451'),
    constant(M, 'inv_pi', '1/π.', '0.31830988618379067154'),
    constant(M, 'inv_sqrtpi', '1/√π.', '0.56418958354775628695'),
    constant(M, 'ln2', 'Natural log of 2.', '0.69314718055994530942'),
    constant(M, 'ln10', 'Natural log of 10.', '2.30258509299404568402'),
    constant(M, 'log2e', 'log₂(e).', '1.44269504088896340736'),
    constant(M, 'log10e', 'log₁₀(e).', '0.43429448190325182765'),
    constant(M, 'egamma', 'The Euler–Mascheroni constant.', '0.57721566490153286061'),
    constant(M, 'inf', 'Positive infinity.', 'infinity'),
    constant(M, 'nan', 'Not-a-number.', 'NaN'),
  ],
  classes: [],
};

const R = 'random';
const random = {
  name: 'random', auto: false, icon: 'symbol-event',
  doc: 'Random numbers. Use the global helpers like `randInt(1, 6)` or make your own seeded `Generator`.',
  functions: [
    fn(R, 'seed', 'Seeds the global random generator so runs are repeatable.', '(value: Int) -> Void'),
    fn(R, 'randInt', 'Random whole number. One argument: `0..max`. Two arguments: `min..max`.', '(max: Int) -> Int', '(min: Int, max: Int) -> Int'),
    fn(R, 'randFloat', 'Random decimal. No argument: `0..1`. One: `0..max`. Two: `min..max`.', '() -> Float', '(max: Float) -> Float', '(min: Float, max: Float) -> Float'),
    fn(R, 'randBool', 'Random true/false. Pass a probability `p` (0..1) for a weighted coin.', '() -> Bool', '(p: Float) -> Bool'),
  ],
  constants: [],
  classes: [{
    kind: 'class', library: R, name: 'Generator',
    doc: 'A random number generator with its own state. `Generator()` is randomly seeded; `Generator(42)` is repeatable.',
    constructors: [parseSig('() -> Generator'), parseSig('(seed: Int) -> Generator')],
    methods: [
      fn(R, 'seed', 'Re-seeds this generator.', '(value: Int) -> Void'),
      fn(R, 'nextInt', 'Random whole number: `0..max` or `min..max`.', '(max: Int) -> Int', '(min: Int, max: Int) -> Int'),
      fn(R, 'nextFloat', 'Random decimal: `0..1`, `0..max` or `min..max`.', '() -> Float', '(max: Float) -> Float', '(min: Float, max: Float) -> Float'),
      fn(R, 'nextBool', 'Random true/false, optionally weighted by probability `p`.', '() -> Bool', '(p: Float) -> Bool'),
    ],
  }],
};

const LIBRARIES = { prelude, math, random };
const LIBRARY_NAMES = Object.keys(LIBRARIES);

/** Methods every array has. `T` is the element type. */
const ARRAY_METHODS = [
  { name: 'length', sig: '() -> Int', ret: () => 'Int', params: [], doc: 'Number of elements.' },
  { name: 'push', sig: '(item: T) -> T[]', ret: (t) => t, params: [{ name: 'item', type: 'T' }], doc: 'Appends `item` to the end. The array grows by one.' },
  { name: 'pop', sig: '() -> T', ret: (t) => t.slice(0, -2), params: [], doc: 'Removes and returns the last element. Runtime error if the array is empty.' },
  { name: 'insert', sig: '(index: Int, item: T) -> T[]', ret: (t) => t, params: [{ name: 'index', type: 'Int' }, { name: 'item', type: 'T' }], doc: 'Inserts `item` at `index` (`0..length`), shifting later elements right.' },
  { name: 'remove', sig: '(index: Int) -> T[]', ret: (t) => t, params: [{ name: 'index', type: 'Int' }], doc: 'Removes the element at `index` (`0..length`).' },
  { name: 'resize', sig: '(size: Int) -> T[]', ret: (t) => t, params: [{ name: 'size', type: 'Int' }], doc: 'Grows or shrinks to `size` elements. New slots are zero-initialized.' },
  { name: 'concat', sig: '(other: T[]) -> T[]', ret: (t) => t, params: [{ name: 'other', type: 'T[]' }], doc: 'Returns a **new** array with the elements of `other` added at the end. The original is unchanged.' },
];

const PRIMITIVES = ['Int', 'Float', 'Bool', 'String'];

function findLibraryOf(name) {
  const out = [];
  for (const lib of Object.values(LIBRARIES)) {
    if (lib.functions.some((f) => f.name === name) || lib.constants.some((c) => c.name === name) || lib.classes.some((c) => c.name === name)) out.push(lib);
  }
  return out;
}

function formatSig(name, sig) {
  return `${name}(${sig.params.map((p) => `${p.name}: ${p.type}`).join(', ')}) -> ${sig.ret}`;
}

module.exports = { LIBRARIES, LIBRARY_NAMES, ARRAY_METHODS, PRIMITIVES, findLibraryOf, formatSig, parseSig };
