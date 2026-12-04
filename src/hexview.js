// The hex view, for binary files and firmware images. Only the rows on screen are drawn, and
// only their bytes are asked for: "r segment offset length", answered with {mode: "bytes", segment, offset, hex}.
// Searching is done by Downlook: "s id f|b segment offset t|h text".
(() => {
  const main = document.querySelector('main.mdv-hex');
  if (!main || !window.chrome || !chrome.webview) return;
  const info = JSON.parse(document.getElementById('mdv-hex-info').textContent);
  const view = document.getElementById('mdv-hexview'), rowsBox = document.getElementById('mdv-rows');
  const head = document.getElementById('mdv-hexhead'), bar = document.getElementById('mdv-bar'), thumb = document.getElementById('mdv-thumb');
  const nav = document.getElementById('mdv-toc');
  const segs = info.segments, titled = info.firmware;  // firmware segments get a title row
  const PAGE = 4096, KEEP = 2048;                       // bytes are kept in pages, up to 8 MB

  // Rows: each segment starts on a whole row of 16 addresses, like a memory map.
  const first = [];  // the first row of each segment
  let total = 0, highest = 0;
  for (const [a, n] of segs) {
    first.push(total);
    total += (titled ? 1 : 0) + Math.ceil((a % 16 + n) / 16);
    highest = Math.max(highest, a + n);
  }
  const digits = Math.max(8, highest.toString(16).length);
  const hex = (v, n) => v.toString(16).toUpperCase().padStart(n, '0');
  const size = n => n < 1024 ? n + ' bytes' : n < 1048576 ? (n / 1024).toFixed(1) + ' KB' : (n / 1048576).toFixed(1) + ' MB';

  function segmentOf(row) {
    let lo = 0, hi = first.length - 1;
    while (lo < hi) {
      const mid = (lo + hi + 1) >> 1;
      if (first[mid] <= row) lo = mid; else hi = mid - 1;
    }
    return lo;
  }
  // What a row shows: a segment title, or up to 16 bytes from offset in a segment, starting at column skip.
  function rowAt(row) {
    const i = segmentOf(row);
    let k = row - first[i];
    if (titled) {
      if (k === 0) return { i, title: true };
      k--;
    }
    const [a, n] = segs[i], base = a - a % 16 + k * 16, from = Math.max(a, base), to = Math.min(a + n, base + 16);
    return { i, base, offset: from - a, skip: from - base, count: to - from };
  }
  function rowOf(i, offset) {
    return first[i] + (titled ? 1 : 0) + Math.floor((segs[i][0] % 16 + offset) / 16);
  }

  // ---- bytes, a page at a time, asked for when needed
  const pages = new Map(), asked = new Set();
  const key = (i, p) => i + '/' + p;
  function byte(i, offset) {
    const k = key(i, Math.floor(offset / PAGE)), p = pages.get(k);
    return p ? p[offset % PAGE] : undefined;
  }
  function ask() {
    const want = new Map();  // segment -> pages missing
    for (let row = Math.max(0, top - rows); row < Math.min(total, top + rows * 2); row++) {
      const r = rowAt(row);
      if (r.title || !r.count) continue;
      for (const p of new Set([Math.floor(r.offset / PAGE), Math.floor((r.offset + r.count - 1) / PAGE)])) {
        const k = key(r.i, p);
        if (pages.has(k)) { const v = pages.get(k); pages.delete(k); pages.set(k, v); continue; }  // recently used
        if (asked.has(k)) continue;
        if (!want.has(r.i)) want.set(r.i, new Set());
        want.get(r.i).add(p);
      }
    }
    for (const [i, set] of want) {
      const list = [...set].sort((x, y) => x - y);
      for (let s = 0; s < list.length;) {
        let e = s;
        while (e + 1 < list.length && list[e + 1] === list[e] + 1 && e - s < 63) e++;
        for (let p = list[s]; p <= list[e]; p++) asked.add(key(i, p));
        chrome.webview.postMessage('r ' + i + ' ' + list[s] * PAGE + ' ' + (list[e] - list[s] + 1) * PAGE);
        s = e + 1;
      }
    }
  }
  function got(m) {
    const n = m.hex.length / 2;
    for (let at = 0; at < n || at === 0; at += PAGE) {
      const len = Math.min(PAGE, n - at), page = new Uint8Array(Math.max(len, 0));
      for (let j = 0; j < len; j++) page[j] = parseInt(m.hex.substr((at + j) * 2, 2), 16);
      const k = key(m.segment, Math.floor((m.offset + at) / PAGE));
      asked.delete(k);
      pages.set(k, page);
      if (n === 0) break;
    }
    while (pages.size > KEEP) pages.delete(pages.keys().next().value);
    draw();
  }

  // ---- drawing
  let top = 0, rows = 1, match = null, picked = null;  // picked: the segment chosen in the sidebar
  const rowHeight = 20, pool = [];
  head.textContent = (titled ? 'Address' : 'Offset').padEnd(digits + 2) +
    [...Array(16).keys()].map(j => hex(j, 2) + (j === 7 ? ' ' : '')).join(' ') + '  Text';
  const esc = s => s.replace(/&/g, '&amp;').replace(/</g, '&lt;');
  const shown = c => c >= 32 && c < 127 ? String.fromCharCode(c) : '.';

  function draw() {
    rows = Math.max(1, Math.floor(rowsBox.clientHeight / rowHeight));
    while (pool.length < rows + 1) {
      const d = document.createElement('div');
      rowsBox.append(d);
      pool.push(d);
    }
    for (let r = 0; r < pool.length; r++) {
      const d = pool[r], row = top + r;
      if (r > rows || row >= total) { d.className = ''; d.textContent = row === 0 && !total ? 'This file is empty.' : ''; continue; }
      const x = rowAt(row);
      if (x.title) {
        const [a, n] = segs[x.i];
        d.className = 'seg';
        d.textContent = 'Segment ' + (x.i + 1) + ' of ' + segs.length + '   0x' + hex(a, digits) + ' – 0x' + hex(a + n - 1, digits) + '   ' + size(n);
        continue;
      }
      let hx = '', tx = '';
      const lit = j => match && match.i === x.i && x.offset + j - x.skip >= match.offset && x.offset + j - x.skip < match.offset + match.length;
      for (let j = 0; j < 16; j++) {
        let h = '  ', c = ' ';
        if (j >= x.skip && j < x.skip + x.count) {
          const b = byte(x.i, x.offset + j - x.skip);
          if (b === undefined) { h = '··'; c = '·'; }
          else { h = hex(b, 2); c = shown(b); }
        }
        const on = lit(j);
        hx += (on ? '<mark>' + h + '</mark>' : h) + (j === 7 ? '  ' : ' ');
        tx += on ? '<mark>' + esc(c) + '</mark>' : esc(c);
      }
      d.className = '';
      d.innerHTML = '<span class="a">' + hex(x.base, digits) + '</span>  ' + hx + ' ' + tx;
    }
    // the scroll bar, for all rows
    const room = bar.clientHeight;
    if (total <= rows) thumb.style.display = 'none';
    else {
      const h = Math.max(30, room * rows / total);
      thumb.style.display = '';
      thumb.style.height = h + 'px';
      thumb.style.top = (room - h) * top / (total - rows) + 'px';
    }
    // the segment at the top, in the sidebar
    if (nav && total) {
      const i = picked ?? segmentOf(top), on = nav.querySelector('a.on'), a = nav.querySelector('a[data-seg="' + i + '"]');
      if (on !== a) {
        if (on) on.classList.remove('on');
        if (a) { a.classList.add('on'); a.scrollIntoView({ block: 'nearest' }); }
      }
    }
  }
  let asking = 0;
  function go(row, pick = null) {
    picked = pick;  // the end of the file may keep a segment chosen in the sidebar from reaching the top
    top = Math.max(0, Math.min(Math.round(row), total - rows));
    draw();
    clearTimeout(asking);
    asking = setTimeout(ask, dragging ? 60 : 0);
  }

  // ---- scrolling
  let wheel = 0, dragging = false;
  view.addEventListener('wheel', e => {
    wheel += e.deltaMode === 1 ? e.deltaY : e.deltaMode === 2 ? e.deltaY * rows : e.deltaY / rowHeight;
    const n = Math.trunc(wheel);
    wheel -= n;
    if (n) go(top + n);
    e.preventDefault();
  }, { passive: false });
  addEventListener('keydown', e => {
    if (e.target === input) return;
    const moves = { ArrowDown: 1, ArrowUp: -1, PageDown: rows - 1, PageUp: 1 - rows };
    if (e.key in moves) go(top + moves[e.key]);
    else if (e.key === 'Home') go(0);
    else if (e.key === 'End') go(total);
    else return;
    e.preventDefault();
  });
  addEventListener('resize', () => go(top));
  thumb.addEventListener('pointerdown', e => {
    dragging = true;
    const grab = e.clientY - thumb.getBoundingClientRect().top;
    thumb.setPointerCapture(e.pointerId);
    thumb.classList.add('drag');
    const move = e => {
      const room = bar.clientHeight - thumb.offsetHeight;
      const y = Math.min(Math.max(e.clientY - bar.getBoundingClientRect().top - grab, 0), room);
      go(y / Math.max(1, room) * (total - rows));
    };
    const up = () => {
      dragging = false;
      thumb.classList.remove('drag');
      thumb.removeEventListener('pointermove', move);
      thumb.removeEventListener('pointerup', up);
      ask();
      view.focus();
    };
    thumb.addEventListener('pointermove', move);
    thumb.addEventListener('pointerup', up);
    e.preventDefault();
  });
  bar.addEventListener('pointerdown', e => {
    if (e.target === bar) go(top + (e.clientY < thumb.getBoundingClientRect().top ? 1 - rows : rows - 1));
  });
  if (nav) nav.addEventListener('click', e => {
    const a = e.target.closest('a[data-seg]');
    if (!a) return;
    e.preventDefault();
    go(first[Number(a.dataset.seg)], Number(a.dataset.seg));
    view.focus();
  });

  // ---- find, in all the bytes
  const box = document.createElement('div');
  box.id = 'mdv-find';
  box.hidden = true;
  box.innerHTML = '<input type="text" spellcheck="false"><button data-kind title="Search for text or for bytes in hex">Text</button><span></span>' +
    '<button data-dir="b" title="Previous (Shift+Enter)">&#x2191;</button><button data-dir="f" title="Next (Enter)">&#x2193;</button>' +
    '<button data-close title="Close (Esc)">&#x2715;</button>';
  document.body.append(box);
  const input = box.querySelector('input'), status = box.querySelector('span'), kindButton = box.querySelector('[data-kind]');
  let bytes = false, searchId = 0, typing = 0, pending = 'f';
  const setKind = b => {
    bytes = b;
    kindButton.textContent = b ? 'Hex' : 'Text';
    input.placeholder = b ? 'Find bytes, like 4F 4B' : 'Find text';
  };
  setKind(false);
  const stopSearch = () => { searchId++; chrome.webview.postMessage('x'); };

  function find(dir, again) {
    stopSearch();
    status.textContent = '';
    const q = input.value.trim();
    if (!q) { match = null; draw(); return; }
    if (!total) return;
    if (bytes && (!/^[0-9a-f\s]+$/i.test(q) || q.replace(/\s+/g, '').length % 2)) {
      status.textContent = 'Use pairs of hex digits';
      return;
    }
    let i, offset;
    if (match) {
      i = match.i;
      offset = dir === 'f' && again ? match.offset + 1 : match.offset;
    } else {  // from the first row on screen
      let row = top;
      while (row < total - 1 && rowAt(row).title) row++;
      const r = rowAt(row);
      i = r.i;
      offset = r.offset || 0;
    }
    pending = dir;
    status.textContent = 'Searching…';
    chrome.webview.postMessage('s ' + searchId + ' ' + dir + ' ' + i + ' ' + offset + ' ' + (bytes ? 'h' : 't') + ' ' + q);
  }
  function found(m) {
    if (m.id !== searchId) return;
    if (m.mode === 'searching') { status.textContent = 'Searching… ' + Math.floor(m.part * 100) + '%'; return; }
    if (m.mode === 'none') { status.textContent = 'No matches'; match = null; draw(); return; }
    status.textContent = m.wrapped ? (pending === 'f' ? 'From the start' : 'From the end') : '';
    match = { i: m.segment, offset: m.offset, length: m.length };
    const row = rowOf(m.segment, m.offset);
    if (row < top || row >= top + rows) go(row - Math.floor(rows / 3));
    else draw();
  }
  function openFind() {
    const sel = getSelection().toString().trim();
    if (sel && !sel.includes('\n')) input.value = sel;
    box.hidden = false;
    chrome.webview.postMessage('o 1');
    input.focus();
    input.select();
  }
  function closeFind() {
    box.hidden = true;
    stopSearch();
    status.textContent = '';
    match = null;
    draw();
    chrome.webview.postMessage('o 0');
    view.focus();
  }
  input.addEventListener('input', () => { clearTimeout(typing); match = null; typing = setTimeout(() => find('f', false), 250); });
  input.addEventListener('keydown', e => {
    if (e.key === 'Enter') { clearTimeout(typing); find(e.shiftKey ? 'b' : 'f', true); e.preventDefault(); }
    if (e.key === 'Escape') { closeFind(); e.preventDefault(); }
  });
  box.addEventListener('click', e => {
    const b = e.target.closest('button');
    if (!b) return;
    if (b.hasAttribute('data-close')) closeFind();
    else if (b.hasAttribute('data-kind')) { setKind(!bytes); match = null; input.focus(); find('f', false); }
    else find(b.dataset.dir, true);
  });

  chrome.webview.addEventListener('message', e => {
    const m = e.data;
    if (m.mode === 'bytes') got(m);
    else if (m.mode === 'searching' || m.mode === 'found' || m.mode === 'none') found(m);
    else if (m.mode === 'find') { if (box.hidden || !m.dir) openFind(); if (m.dir) find(m.dir, true); }
  });
  addEventListener('focus', () => { if (box.hidden && !dragging) view.focus(); });
  view.focus();
  go(0);
})();
