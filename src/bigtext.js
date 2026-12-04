// Shows a big text file a part at a time. Downlook reads the parts from the file when asked
// with "mode offset bytes" ('a' from the line at offset, 'f' forward, 'b' before, 'e' the end),
// and answers with {mode, start, end, size, text}, or {mode: "changed", size} when the file changes.
(() => {
  const view = document.getElementById('mdv-lines'), bar = document.getElementById('mdv-bar'), thumb = document.getElementById('mdv-thumb');
  if (!view || !window.chrome || !chrome.webview) return;
  const log = document.querySelector('main').hasAttribute('data-log');
  const FIRST = 1 << 20, MORE = 512 << 10, KEEP = 3 << 20;
  let start = 0, end = 0, size = 0, waiting = false, follow = false, dragging = false, timer = 0;

  const send = (mode, offset, bytes) => {
    waiting = true;
    chrome.webview.postMessage(mode + ' ' + Math.max(0, Math.floor(offset)) + ' ' + bytes);
  };
  const atBottom = () => view.scrollHeight - view.scrollTop - view.clientHeight < 8;
  // Keeps the text on screen still while text above it is added or removed.
  const steady = change => { const h = view.scrollHeight; change(); view.scrollTop += view.scrollHeight - h; };

  // The scroll bar shows the place in the whole file, not just in the part that is loaded.
  function update() {
    if (dragging) return;
    const h = view.scrollHeight || 1, part = end - start;
    const top = start + part * view.scrollTop / h, shown = part * view.clientHeight / h;
    if (!size || shown >= size) { thumb.style.display = 'none'; return; }
    const room = bar.clientHeight, height = Math.max(30, room * shown / size);
    thumb.style.display = '';
    thumb.style.height = height + 'px';
    thumb.style.top = (room - height) * Math.min(1, top / Math.max(1, size - shown)) + 'px';
  }

  // Loads more when the view comes near the start or end of the loaded part.
  function more() {
    if (waiting || dragging) return;
    const margin = view.clientHeight * 3;
    if (view.scrollTop < margin && start > 0) send('b', start, MORE);
    else if (view.scrollHeight - view.scrollTop - view.clientHeight < margin && end < size) send('f', end, MORE);
  }

  const jump = fraction => fraction >= 0.999 ? send('e', 0, FIRST) : send('a', fraction * size, FIRST);

  chrome.webview.addEventListener('message', e => {
    const m = e.data;
    if (m.mode === 'searching' || m.mode === 'found' || m.mode === 'none') { found(m); return; }
    if (m.mode === 'find') { if (box.hidden || !m.dir) openFind(); if (m.dir) find(m.dir, true); return; }
    if (m.mode === 'changed') {
      const old = size;
      size = m.size;
      if (size < end) jump(log ? 1 : 0);  // shorter: it was replaced
      else if (end === old && size > old && !waiting) { follow = atBottom(); send('f', end, MORE); }
      update();
      return;
    }
    waiting = false;
    size = m.size;
    const part = document.createElement('span');
    part.textContent = m.text;
    part.dataset.bytes = m.end - m.start;
    if (m.mode === 'a' || m.mode === 'e') {
      view.replaceChildren(part);
      start = m.start;
      end = m.end;
      view.scrollTop = m.mode === 'e' ? view.scrollHeight : 0;
    } else if (m.mode === 'f' && m.start === end) {
      view.append(part);
      end = m.end;
      while (end - start > KEEP && view.childNodes.length > 1)
        steady(() => { start += Number(view.firstChild.dataset.bytes); view.firstChild.remove(); });
      if (follow) view.scrollTop = view.scrollHeight;
    } else if (m.mode === 'b' && m.end === start) {
      steady(() => view.prepend(part));
      start = m.start;
      while (end - start > KEEP && view.childNodes.length > 1) {
        end -= Number(view.lastChild.dataset.bytes);
        view.lastChild.remove();
      }
    }
    follow = false;
    if (goal && (m.mode === 'a' || m.mode === 'e')) {  // the part with the match the search found
      const g = goal;
      goal = null;
      const line = view.textContent.indexOf('\n'), hits = matches(view.textContent, 0, line < 0 ? Infinity : line + 1);
      if (hits.length) select(g.dir === 'f' ? hits[0] : hits[hits.length - 1]);
    }
    update();
    markAll();
    more();
  });

  // ---- Find, in the whole file. The loaded part is searched here; if the match is not in it,
  // Downlook searches the rest of the file a part at a time, and the part with the match is loaded.
  const box = document.createElement('div');
  box.id = 'mdv-find';
  box.hidden = true;
  box.innerHTML = '<input type="text" spellcheck="false" placeholder="Find in file"><span></span>' +
    '<button data-dir="b" title="Previous (Shift+Enter)">&#x2191;</button><button data-dir="f" title="Next (Enter)">&#x2193;</button>' +
    '<button data-close title="Close (Esc)">&#x2715;</button>';
  document.body.append(box);
  const input = box.querySelector('input'), status = box.querySelector('span');
  const canMark = window.CSS && CSS.highlights && window.Highlight;
  let cur = null, searchId = 0, goal = null, typing = 0, pending = 'f';

  const pattern = () => new RegExp(input.value.replace(/[.*+?^${}()|[\]\\]/g, '\\$&'), 'gi');
  // The matches in text between from and to, as [index, length].
  function matches(text, from = 0, to = Infinity, limit = Infinity) {
    const out = [], re = pattern();
    if (!input.value) return out;
    re.lastIndex = from;
    for (let m; out.length < limit && (m = re.exec(text)) && m.index < to;) out.push([m.index, m[0].length]);
    return out;
  }
  // Between a place in the loaded text and a text node with an offset.
  function locate(index, end) {
    for (const s of view.childNodes) {
      const n = s.firstChild, len = n ? n.length : 0;
      if (n && (index < len || (end && index === len))) return [n, index];
      index -= len;
    }
    return null;
  }
  function indexOf(node, offset) {
    let i = 0;
    for (const s of view.childNodes) {
      if (s.firstChild === node) return i + offset;
      i += s.firstChild ? s.firstChild.length : 0;
    }
    return -1;
  }
  function range(index, length) {
    const a = locate(index), b = locate(index + length, true);
    if (!a || !b) return null;
    const r = new Range();
    r.setStart(a[0], a[1]);
    r.setEnd(b[0], b[1]);
    return r;
  }
  // The place of the first line on screen, to search from there.
  function top() {
    const r = view.getBoundingClientRect(), c = document.caretRangeFromPoint(r.left + 40, r.top + 30);
    const i = c && c.startContainer.nodeType === 3 && view.contains(c.startContainer) ? indexOf(c.startContainer, c.startOffset) : -1;
    return Math.max(0, i);
  }
  function select(hit) {
    const r = range(hit[0], hit[1]);
    if (!r) return;
    cur = { node: r.startContainer, offset: r.startOffset, length: hit[1] };
    if (canMark) { const now = new Highlight(r); now.priority = 1; CSS.highlights.set('mdv-find-now', now); }
    const box = r.getBoundingClientRect(), v = view.getBoundingClientRect();
    if (box.top < v.top + 40 || box.bottom > v.bottom - 40) view.scrollTop += box.top - v.top - view.clientHeight / 3;
    markAll();
  }
  // Marks the other matches in the loaded part, up to a limit.
  function markAll() {
    if (!canMark) return;
    if (box.hidden || !input.value) { CSS.highlights.delete('mdv-find-all'); return; }
    const all = new Highlight();
    for (const hit of matches(view.textContent, 0, Infinity, 5000)) { const r = range(hit[0], hit[1]); if (r) all.add(r); }
    CSS.highlights.set('mdv-find-all', all);
  }
  function stopSearch() {  // a search of the file that runs, and its result, are no longer wanted
    goal = null;
    searchId++;
    chrome.webview.postMessage('x');
  }
  function clearFind() {
    cur = null;
    stopSearch();
    if (canMark) { CSS.highlights.delete('mdv-find-now'); CSS.highlights.delete('mdv-find-all'); }
  }

  // Finds the next match ('f') or the one before ('b'). `again` moves on from the current match;
  // otherwise (while typing) the current match may stay, if it still matches.
  function find(dir, again) {
    stopSearch();
    status.textContent = '';
    if (!input.value) { clearFind(); markAll(); return; }
    const text = view.textContent, here = cur && cur.node.isConnected ? indexOf(cur.node, cur.offset) : -1;
    let hit;
    if (dir === 'f') {
      const from = here < 0 ? top() : again ? here + 1 : here;
      hit = matches(text, from, Infinity, 1)[0];
    } else {
      const before = matches(text, 0, here < 0 ? top() : here);
      hit = before[before.length - 1];
    }
    if (hit) { select(hit); return; }
    // not in the loaded part: Downlook searches on from its end, or back from its start
    status.textContent = 'Searching…';
    chrome.webview.postMessage('s ' + searchId + ' ' + dir + ' ' + (dir === 'f' ? end : start) + ' ' + input.value);
    pending = dir;
  }
  function found(m) {
    if (m.id !== searchId) return;
    if (m.mode === 'searching') status.textContent = 'Searching… ' + Math.floor(m.part * 100) + '%';
    else if (m.mode === 'none') { status.textContent = 'No matches'; markAll(); }
    else {
      status.textContent = m.wrapped ? (pending === 'f' ? 'From the start' : 'From the end') : '';
      goal = { dir: pending };
      send('a', m.at, FIRST);
    }
  }

  function openFind() {
    const sel = getSelection().toString();
    if (sel && !sel.includes('\n')) input.value = sel;
    box.hidden = false;
    chrome.webview.postMessage('o 1');
    input.focus();
    input.select();
    markAll();
  }
  function closeFind() {
    box.hidden = true;
    clearFind();
    status.textContent = '';
    chrome.webview.postMessage('o 0');
    view.focus();
  }
  input.addEventListener('input', () => { clearTimeout(typing); typing = setTimeout(() => find('f', false), 200); });
  input.addEventListener('keydown', e => {
    if (e.key === 'Enter') { clearTimeout(typing); find(e.shiftKey ? 'b' : 'f', true); e.preventDefault(); }
    if (e.key === 'Escape') { closeFind(); e.preventDefault(); }
  });
  box.addEventListener('click', e => {
    const b = e.target.closest('button');
    if (!b) return;
    if (b.hasAttribute('data-close')) closeFind();
    else find(b.dataset.dir, true);
  });
  addEventListener('keydown', e => {
    if (e.ctrlKey && !e.shiftKey && !e.altKey && e.key.toLowerCase() === 'f') { openFind(); e.preventDefault(); }
    else if (e.key === 'F3') { if (box.hidden) openFind(); find(e.shiftKey ? 'b' : 'f', true); e.preventDefault(); }
    else if (e.key === 'Escape' && !box.hidden) { closeFind(); e.preventDefault(); }
  }, true);

  view.addEventListener('scroll', () => { update(); more(); });
  addEventListener('resize', update);

  thumb.addEventListener('pointerdown', e => {
    dragging = true;
    const grab = e.clientY - thumb.getBoundingClientRect().top;
    thumb.setPointerCapture(e.pointerId);
    thumb.classList.add('drag');
    const move = e => {
      const room = bar.clientHeight - thumb.offsetHeight;
      const y = Math.min(Math.max(e.clientY - bar.getBoundingClientRect().top - grab, 0), room);
      thumb.style.top = y + 'px';
      clearTimeout(timer);
      timer = setTimeout(() => jump(y / Math.max(1, room)), 50);
    };
    const up = () => {
      dragging = false;
      thumb.classList.remove('drag');
      thumb.removeEventListener('pointermove', move);
      thumb.removeEventListener('pointerup', up);
      view.focus();
    };
    thumb.addEventListener('pointermove', move);
    thumb.addEventListener('pointerup', up);
    e.preventDefault();
  });
  bar.addEventListener('pointerdown', e => {  // a page up or down
    if (e.target !== bar) return;
    view.scrollTop += (e.clientY < thumb.getBoundingClientRect().top ? -0.9 : 0.9) * view.clientHeight;
  });
  addEventListener('keydown', e => {
    if (e.ctrlKey && e.key === 'Home') { jump(0); e.preventDefault(); }
    if (e.ctrlKey && e.key === 'End') { jump(1); e.preventDefault(); }
  });

  addEventListener('focus', () => { if (!dragging && box.hidden) view.focus(); });  // so the keys scroll the text
  view.focus();
  log ? send('e', 0, FIRST) : send('a', 0, FIRST);
})();
