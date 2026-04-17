/**
 * Range grid: 13x13 matrix for selecting villain hand ranges.
 * Rows/cols: A K Q J T 9 8 7 6 5 4 3 2
 * Lower triangle (row > col): offsuit (e.g. AKo)
 * Upper triangle (row < col): suited (e.g. AKs)
 * Diagonal: pairs (e.g. AA)
 */

const RANKS = 'AKQJT98765432';

function handLabel(row, col) {
  const rHi = Math.min(row, col);
  const rLo = Math.max(row, col);
  const cHi = RANKS[rHi];
  const cLo = RANKS[rLo];
  if (row === col) return cHi + cLo;
  if (row < col) return cHi + cLo + 's';
  return cHi + cLo + 'o';
}

function gridToRangeString(grid) {
  const parts = [];
  for (let row = 0; row < 13; row++) {
    for (let col = 0; col < 13; col++) {
      const w = grid[row][col];
      if (w <= 0) continue;
      const label = handLabel(row, col);
      parts.push(w >= 0.99 ? label : `${label}:${w.toFixed(2)}`);
    }
  }
  return parts.length ? parts.join(',') : '';
}

function rangeStringToGrid(str) {
  const grid = Array(13).fill(null).map(() => Array(13).fill(0));
  if (!str || !str.trim()) return grid;

  const tokens = str.split(/[,;]/).map(t => t.trim()).filter(Boolean);
  for (const token of tokens) {
    let w = 1;
    let t = token;
    const colon = t.indexOf(':');
    if (colon >= 0) {
      w = parseFloat(t.slice(colon + 1)) || 1;
      t = t.slice(0, colon).trim();
    }
    const [row, col] = parseHandToken(t);
    if (row >= 0 && col >= 0) grid[row][col] = w;
  }
  return grid;
}

function parseHandToken(t) {
  if (t.length === 2) {
    const r1 = RANKS.indexOf(t[0].toUpperCase());
    const r2 = RANKS.indexOf(t[1].toUpperCase());
    if (r1 >= 0 && r2 >= 0 && r1 === r2) {
      const row = 12 - (12 - r1);
      return [r1, r1];
    }
  }
  if (t.length === 3) {
    const r1 = RANKS.indexOf(t[0].toUpperCase());
    const r2 = RANKS.indexOf(t[1].toUpperCase());
    const s = t[2].toLowerCase();
    if (r1 >= 0 && r2 >= 0 && r1 !== r2) {
      const lo = Math.min(r1, r2);
      const hi = Math.max(r1, r2);
      if (s === 's') return [lo, hi];
      if (s === 'o') return [hi, lo];
    }
  }
  return [-1, -1];
}

function createRangeGrid(container, options = {}) {
  const { onChange, initialRange = '' } = options;
  const grid = rangeStringToGrid(initialRange);

  container.innerHTML = '';
  container.className = 'range-grid';

  const table = document.createElement('table');
  const thead = document.createElement('thead');
  const tr = document.createElement('tr');
  tr.appendChild(document.createElement('th'));
  for (let i = 0; i < 13; i++) {
    const th = document.createElement('th');
    th.textContent = RANKS[i];
    tr.appendChild(th);
  }
  thead.appendChild(tr);
  table.appendChild(thead);

  const tbody = document.createElement('tbody');
  for (let row = 0; row < 13; row++) {
    const tr = document.createElement('tr');
    const th = document.createElement('th');
    th.textContent = RANKS[row];
    tr.appendChild(th);
    for (let col = 0; col < 13; col++) {
      const td = document.createElement('td');
      td.dataset.row = row;
      td.dataset.col = col;
      td.title = handLabel(row, col);
      updateCellStyle(td, grid[row][col]);
      td.addEventListener('click', (e) => {
        if (e.shiftKey) {
          grid[row][col] = 0;
        } else {
          grid[row][col] = grid[row][col] >= 0.99 ? 0 : (grid[row][col] >= 0.01 ? 1 : 0.5);
        }
        updateCellStyle(td, grid[row][col]);
        onChange && onChange(gridToRangeString(grid));
      });
      tr.appendChild(td);
    }
    tbody.appendChild(tr);
  }
  table.appendChild(tbody);
  container.appendChild(table);

  function updateCellStyle(td, w) {
    td.className = 'range-cell';
    if (w >= 0.99) td.classList.add('full');
    else if (w >= 0.01) td.classList.add('partial');
    else td.classList.remove('full', 'partial');
  }

  return {
    getRange: () => gridToRangeString(grid),
    setRange: (str) => {
      const g = rangeStringToGrid(str);
      for (let r = 0; r < 13; r++)
        for (let c = 0; c < 13; c++)
          grid[r][c] = g[r][c];
      container.querySelectorAll('td[data-row]').forEach(td => {
        const r = parseInt(td.dataset.row, 10);
        const c = parseInt(td.dataset.col, 10);
        updateCellStyle(td, grid[r][c]);
      });
    },
  };
}

if (typeof module !== 'undefined' && module.exports) {
  module.exports = { createRangeGrid, gridToRangeString, rangeStringToGrid };
}
