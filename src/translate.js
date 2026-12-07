// CID page translator. Runs in an isolated world: the page cannot see or touch it.
//  start()        collects the page text by block (paragraph, button, cell…) and
//                 returns {b: first index, h: [HTML of each block]} to translate.
//  apply(b, list) applies the translations of blocks b, b+1…
//  more()         what is new since last time (self-updating pages), or null.
//  restore()      reverts to the original text.
// Each text in a block is tagged (<a i=N>…</a>): the translator sees the whole sentence,
// with its meaning, and each translated piece goes back in place with its formatting (links, bold).
(() => {
  if (window.__cidTr) return;

  const SKIP = 'script,style,noscript,textarea,code,pre,kbd,samp,var,svg,math,template,iframe,object,canvas,' +
               'select,option,[translate="no"],.notranslate,[contenteditable=""],[contenteditable="true"]';
  const INLINE = new Set(['A', 'ABBR', 'ACRONYM', 'B', 'BDI', 'BDO', 'BIG', 'CITE', 'DATA', 'DEL', 'DFN', 'EM',
                          'FONT', 'I', 'INS', 'LABEL', 'MARK', 'Q', 'S', 'SMALL', 'SPAN', 'STRIKE', 'STRONG',
                          'SUB', 'SUP', 'TIME', 'TT', 'U']);
  const MAX = 2500;       // max characters per block
  const LETTER = /\p{L}/u;

  let units = [];         // blocks pending translation: {nodes, orig, ws}
  const done = new Map(); // text node → {orig, value}
  let active = false, dirty = false, observer = null;

  const esc = s => s.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');

  function blockOf(node) {
    let e = node.parentElement;
    while (e && INLINE.has(e.tagName) && e.parentElement) e = e.parentElement;
    return e;
  }

  function makeUnit(nodes) {
    const orig = nodes.map(n => n.nodeValue);
    const ws = orig.map(v => { const m = /^(\s*)[\s\S]*?(\s*)$/.exec(v); return [m[1], m[2]]; });
    const texts = orig.map(v => v.trim());
    let html;
    if (nodes.length === 1) {
      html = esc(texts[0]);
    } else {
      html = '';
      texts.forEach((t, i) => {
        if (i && (ws[i - 1][1] || ws[i][0])) html += ' ';
        html += '<a i=' + i + '>' + esc(t) + '</a>';
      });
    }
    units.push({ nodes, orig, ws });
    return html;
  }

  function collect() {
    const groups = new Map();
    const skip = new Map();
    const walker = document.createTreeWalker(document.documentElement, NodeFilter.SHOW_TEXT);
    for (let n; (n = walker.nextNode());) {
      const v = n.nodeValue;
      if (!LETTER.test(v)) continue;
      const p = n.parentElement;
      if (!p) continue;
      let s = skip.get(p);
      if (s === undefined) skip.set(p, s = !!p.closest(SKIP));
      if (s) continue;
      const d = done.get(n);
      if (d && d.value === v) continue; // already translated (again if the page changed it)
      const b = blockOf(n);
      let g = groups.get(b);
      if (!g) groups.set(b, g = []);
      g.push(n);
    }
    const out = [];
    for (const nodes of groups.values()) {
      let chunk = [], len = 0;
      for (const n of nodes) {
        if (chunk.length && len + n.nodeValue.length > MAX) { out.push(makeUnit(chunk)); chunk = []; len = 0; }
        chunk.push(n);
        len += n.nodeValue.length;
      }
      if (chunk.length) out.push(makeUnit(chunk));
    }
    return out;
  }

  function parts(unit, html) {
    const t = document.createElement('template'); // runs nothing: only its text is read
    t.innerHTML = html;
    if (unit.nodes.length === 1) return [t.content.textContent];
    // If the language changes word order ("the <b>red</b> car" → "el auto <b>rojo</b>"), whatever
    // arrives out of order stays in the current piece: the text reads in the right order
    // even if that formatting (the bold) is lost.
    const out = unit.nodes.map(() => '');
    let cur = -1;
    const add = s => {
      s = s.trim();
      const k = Math.max(cur, 0);
      if (s) out[k] += (out[k] ? ' ' : '') + s;
    };
    for (const c of t.content.childNodes) {
      if (c.nodeType === 1 && c.hasAttribute('i')) {
        const i = +c.getAttribute('i');
        if (i >= 0 && i < out.length && i > cur) cur = i;
      }
      add(c.textContent);
    }
    return out;
  }

  function apply(base, list) {
    if (!active) return;
    list.forEach((html, k) => {
      const unit = units[base + k];
      if (!unit || typeof html !== 'string') return;
      units[base + k] = null;
      const texts = parts(unit, html);
      unit.nodes.forEach((n, i) => {
        if (!n.isConnected || n.nodeValue !== unit.orig[i]) return; // the page changed it in the meantime
        const value = unit.ws[i][0] + texts[i] + unit.ws[i][1];
        done.set(n, { orig: unit.orig[i], value });
        n.nodeValue = value;
      });
    });
  }

  function start() {
    restore();
    active = true;
    observer = new MutationObserver(() => { dirty = true; });
    observer.observe(document.documentElement, { childList: true, subtree: true, characterData: true });
    return { b: 0, h: collect() };
  }

  function more() {
    if (!active || !dirty) return null;
    dirty = false;
    if (done.size > 20000) for (const n of done.keys()) if (!n.isConnected) done.delete(n);
    const b = units.length;
    const h = collect();
    return h.length ? { b, h } : null;
  }

  function restore() {
    active = false;
    if (observer) observer.disconnect();
    observer = null;
    for (const [n, d] of done) if (n.isConnected && n.nodeValue === d.value) n.nodeValue = d.orig;
    done.clear();
    units = [];
  }

  // Language declared by the page and a sample of its text (to detect it if undeclared).
  function language() {
    const meta = document.querySelector('meta[http-equiv="content-language" i]');
    return (document.documentElement.lang || (meta && meta.content) || '').trim();
  }
  function sample() {
    return (document.body ? document.body.innerText : '').replace(/\s+/g, ' ').trim().slice(0, 400);
  }

  window.__cidTr = { start, apply, more, restore, language, sample };
})();
