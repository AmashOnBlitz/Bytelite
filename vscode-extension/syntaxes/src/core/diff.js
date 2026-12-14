'use strict';
/**
 * Tiny line diff. Returns the list of changed regions between two line arrays as
 * `{ aStart, aEnd, bStart, bEnd }` (end exclusive). Used to turn "the whole formatted file" into a
 * handful of small edits, so the editor's caret and undo stack are left alone.
 */
function lineHunks(a, b) {
  let pre = 0;
  while (pre < a.length && pre < b.length && a[pre] === b[pre]) pre++;
  let suf = 0;
  while (suf < a.length - pre && suf < b.length - pre && a[a.length - 1 - suf] === b[b.length - 1 - suf]) suf++;
  const n = a.length - pre - suf, m = b.length - pre - suf;
  if (n === 0 && m === 0) return [];
  // Too big for the O(n*m) table? One region is still correct, just coarser.
  if (n * m > 4e6) return [{ aStart: pre, aEnd: pre + n, bStart: pre, bEnd: pre + m }];

  // LCS table over the differing middle.
  const w = m + 1;
  const t = new Uint32Array((n + 1) * w);
  for (let i = n - 1; i >= 0; i--) {
    for (let j = m - 1; j >= 0; j--) {
      t[i * w + j] = a[pre + i] === b[pre + j] ? t[(i + 1) * w + j + 1] + 1 : Math.max(t[(i + 1) * w + j], t[i * w + j + 1]);
    }
  }
  const hunks = [];
  let i = 0, j = 0, cur = null;
  const close = () => { if (cur) { hunks.push(cur); cur = null; } };
  while (i < n || j < m) {
    if (i < n && j < m && a[pre + i] === b[pre + j]) { close(); i++; j++; continue; }
    if (!cur) cur = { aStart: pre + i, aEnd: pre + i, bStart: pre + j, bEnd: pre + j };
    if (j < m && (i >= n || t[i * w + j + 1] >= t[(i + 1) * w + j])) { j++; cur.bEnd = pre + j; } else { i++; cur.aEnd = pre + i; }
  }
  close();
  return hunks;
}

module.exports = { lineHunks };
