'use strict';

// ============================ WIISB Search (wiisb://search?q=…) ============================
// The browser's own search engine. The first answer comes from this PC (pages you visited, bookmarks, history, open tabs, a
// calculator) and never touches the network; the web part follows and is merged into one ranking by the browser itself.

WB.pages.search = async function (root, ctx) {
  const query = (ctx.query || '').trim();
  document.title = query ? query + ' – WIISB Search' : 'WIISB Search';

  const input = el('input', { type: 'text', value: query, placeholder: 'Search your pages, bookmarks and the web', autofocus: true, 'aria-label': 'Search', autocomplete: 'off', spellcheck: 'false' });
  const go = (q) => { q = q.trim(); if (q) location.assign('wiisb://search?q=' + encodeURIComponent(q)); };
  const form = el('form', { class: 'search sr-box', onsubmit: (e) => { e.preventDefault(); go(input.value); } },
    el('span', { class: 'muted', text: '🔍' }), input, el('button', { class: 'btn accent', type: 'submit', text: 'Search' }));

  const head = el('header', { class: 'sr-head' },
    el('a', { class: 'sr-brand', href: 'wiisb://newtab/', title: 'New tab' }, el('img', { src: 'logo.png', alt: '' }), el('span', { class: 'sr-word' }, el('b', { text: 'WIISB' }), ' Search')),
    form);

  const tabsBar = el('nav', { class: 'sr-tabs', 'aria-label': 'Result types' });
  const instant = el('div', { class: 'sr-instant' });
  const status = el('div', { class: 'sr-status', 'aria-live': 'polite' });
  const list = el('div', { class: 'sr-list' });
  const foot = el('footer', { class: 'sr-foot' });
  root.append(el('div', { class: 'page sr-page' }, head, tabsBar, instant, status, list, foot));

  let filter = 'all';
  let results = [];
  let card = null;
  let stats = null;
  let others = [];
  let crawlInfo = null;      // the crawler's status line in the footer

  // While the page is open and the crawler is on, keep that status line fresh (only that line, so nothing being typed is disturbed).
  setInterval(async () => {
    if (document.hidden || !stats || !stats.crawl || !stats.crawl.on || !crawlInfo || !crawlInfo.isConnected) return;
    try {
      const c = await api('search.crawl.status');
      stats.crawl = c;
      if (c.on) crawlInfo.textContent = crawlText(c); else renderFoot();
    } catch { /* the status line just keeps its last text */ }
  }, 6000);

  document.addEventListener('keydown', (e) => {
    const typing = /^(input|textarea|select)$/i.test(document.activeElement.tagName);
    if (e.key === '/' && !typing && !e.ctrlKey && !e.metaKey) { e.preventDefault(); input.focus(); input.select(); }
    if ((e.key === 'ArrowDown' || e.key === 'ArrowUp') && !e.ctrlKey && !e.altKey) {
      const links = [...list.querySelectorAll('.sr-title')];
      if (!links.length) return;
      const i = links.indexOf(document.activeElement);
      if (e.key === 'ArrowDown' && (i >= 0 || typing)) { e.preventDefault(); (links[i + 1] || links[links.length - 1]).focus(); }
      else if (e.key === 'ArrowUp' && i >= 0) { e.preventDefault(); if (i === 0) { input.focus(); input.select(); } else links[i - 1].focus(); }
    }
  });

  if (!query) { renderEmpty(); loadStats(); return; }

  // ---- 1. instant, local ----
  let local;
  try { local = await api('search.local', { q: query }); }
  catch (e) { status.append(el('div', { class: 'note', text: e.message })); return; }
  results = local.results; stats = local.stats; others = local.others;
  renderInstant(local.instant);
  render();

  // ---- 2. the web, merged into the same ranking ----
  if (!stats.webOn) {
    status.append(el('div', { class: 'sr-note', text: 'Bing and Wikipedia results are switched off — showing this PC and WIISB Search\'s own index. ' }, el('a', { href: 'wiisb://settings/', text: 'Change in Settings' })));
    renderFoot();
    return;
  }
  const skel = skeleton();
  status.append(el('div', { class: 'sr-searching' }, el('span', { class: 'sr-dots' }, el('i'), el('i'), el('i')), ' Searching the web…'));
  list.append(skel);
  try {
    const web = await api('search.web', { q: query });
    skel.remove();
    clear(status);
    results = web.results; card = web.card;
    renderCard();
    for (const n of web.notes || []) status.append(el('div', { class: 'sr-note warn', text: n }));
    if (!web.webCount && !(web.notes || []).length) status.append(el('div', { class: 'sr-note', text: 'The web sources had nothing for this search.' }));
    render(true);
  } catch (e) {
    skel.remove(); clear(status);
    status.append(el('div', { class: 'sr-note warn', text: 'The web part of the search failed: ' + e.message }));
  }
  renderFoot();

  // ================= rendering =================

  function sourceKinds(r) {
    const s = r.sources;
    return { index: s.includes('index'), crawl: s.includes('crawl'), bookmark: s.includes('bookmark'), history: s.includes('history'), tab: s.includes('tab'), web: s.includes('web') || s.includes('wiki') || s.includes('crawl') };
  }

  function matches(r) {
    const k = sourceKinds(r);
    switch (filter) {
      case 'mine': return k.index || k.bookmark || k.history || k.tab;
      case 'web': return k.web;
      case 'crawl': return k.crawl;
      case 'bookmark': return k.bookmark;
      case 'history': return k.history;
      case 'tab': return k.tab;
      default: return true;
    }
  }

  function renderTabs() {
    const count = (f) => results.filter((r) => { const k = sourceKinds(r); return f(k); }).length;
    const defs = [
      ['all', 'All', results.length],
      ['mine', 'On this PC', count((k) => k.index || k.bookmark || k.history || k.tab)],
      ['web', 'Web', count((k) => k.web)],
      ['crawl', 'WIISB index', count((k) => k.crawl)],
      ['bookmark', 'Bookmarks', count((k) => k.bookmark)],
      ['history', 'History', count((k) => k.history)],
      ['tab', 'Open tabs', count((k) => k.tab)],
    ];
    clear(tabsBar);
    for (const [id, name, n] of defs) {
      if (id !== 'all' && id !== filter && n === 0) continue;
      tabsBar.append(el('button', { class: 'chip' + (filter === id ? ' on' : ''), type: 'button', onclick: () => { filter = id; render(); } }, name, el('span', { class: 'sr-count', text: String(n) })));
    }
  }

  function render(fromWeb) {
    renderTabs();
    for (const c of [...list.children]) if (!c.classList.contains('sr-skel')) c.remove();
    const shown = results.filter(matches);
    const frag = document.createDocumentFragment();
    shown.forEach((r, i) => frag.append(resultRow(r, i)));
    list.prepend(frag);
    if (!shown.length && !fromWeb && stats && !stats.webOn) {
      list.prepend(el('div', { class: 'empty' }, 'Nothing found on this PC for “' + query + '”.'));
    } else if (!shown.length && (fromWeb || !stats.webOn)) {
      list.prepend(el('div', { class: 'empty' }, filter === 'all' ? 'No results for “' + query + '”.' : 'Nothing in this view — try “All”.'));
    }
  }

  function resultRow(r, i) {
    const k = sourceKinds(r);
    const badges = el('span', { class: 'sr-badges' });
    if (k.bookmark) badges.append(el('span', { class: 'sr-badge bm', title: 'In your bookmarks', text: '★ Bookmark' }));
    if (k.tab) badges.append(el('span', { class: 'sr-badge tab', title: 'Open in a tab right now', text: '▣ Open' }));
    if (r.visits > 0) badges.append(el('span', { class: 'sr-badge', title: 'Times you visited', text: '↺ ' + r.visits + '×' }));
    else if (k.history) badges.append(el('span', { class: 'sr-badge', text: '↺ Visited' }));
    if (k.index) badges.append(el('span', { class: 'sr-badge idx', title: 'Found in the text of a page you visited', text: '⌕ Your index' }));
    if (k.crawl) badges.append(el('span', { class: 'sr-badge idx', title: 'Found in WIISB Search\'s own index of the web, built on this PC', text: '◎ WIISB index' }));

    let path = '';
    try { const u = new URL(r.url); path = (u.pathname + u.search).replace(/\/$/, ''); if (path.length > 60) path = path.slice(0, 58) + '…'; } catch { /* keep empty */ }

    const forget = (k.index || k.crawl) ? el('button', { class: 'btn ghost sr-forget', type: 'button', title: 'Remove this page from WIISB Search (history is not changed)', text: 'Forget',
      onclick: async (e) => {
        e.preventDefault();
        const row = e.target.closest('.sr-item');
        row.classList.add('leaving');
        const s = await guard(() => api('search.forget', { url: r.url }));
        if (s) { stats = s; }
        setTimeout(() => { results = results.filter((x) => x !== r); render(); renderFoot(); }, 220 * (WB.anim ?? 1));
      } }) : null;

    return el('article', { class: 'sr-item', style: { '--i': Math.min(i, 14) } },
      el('div', { class: 'sr-url' }, favicon(r.host, r.title), el('span', { class: 'sr-host', text: r.host.replace(/^www\./, '') }), path ? el('span', { class: 'sr-path', text: '› ' + path.replace(/\//g, ' › ').replace(/^ › /, '') }) : null, badges, forget),
      el('a', { class: 'sr-title', href: r.url, text: r.title || r.url }),
      r.snippet ? el('p', { class: 'sr-snippet' }, highlight(r.snippet)) : null);
  }

  // Snippets from the index carry U+0001…U+0002 around the matched words; web snippets get the query words marked here.
  function highlight(text) {
    const out = document.createDocumentFragment();
    if (/[\u0001\u0002]/.test(text)) {
      let on = false;
      for (const part of text.split(/([\u0001\u0002])/)) {
        if (part === '\u0001') on = true; else if (part === '\u0002') on = false;
        else if (part) out.append(on ? el('mark', { text: part }) : document.createTextNode(part));
      }
      return out;
    }
    const words = [...new Set(query.toLowerCase().split(/[^\p{L}\p{N}]+/u).filter((w) => w.length > 1))];
    if (!words.length) { out.append(text); return out; }
    const rx = new RegExp('(' + words.map((w) => w.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')).join('|') + ')', 'giu');
    for (const part of text.split(rx)) {
      if (!part) continue;
      out.append(rx.test(part) && words.includes(part.toLowerCase()) ? el('mark', { text: part }) : document.createTextNode(part));
      rx.lastIndex = 0;
    }
    return out;
  }

  function renderInstant(i) {
    clear(instant);
    if (!i) return;
    instant.append(el('div', { class: 'sr-calc card' },
      el('div', { class: 'muted small', text: i.expression + ' =' }),
      el('div', { class: 'sr-calc-val', text: i.value }),
      el('button', { class: 'btn ghost', type: 'button', text: 'Copy', onclick: () => { navigator.clipboard.writeText(i.value.replace(/,/g, '')).then(() => toast('Copied ' + i.value)).catch(() => toast('Could not copy.')); } })));
  }

  function renderCard() {
    for (const old of instant.querySelectorAll('.sr-card')) old.remove();
    if (!card) return;
    instant.append(el('div', { class: 'sr-card card' },
      card.image ? el('img', { src: card.image, alt: '' }) : null,
      el('div', { class: 'sr-card-body' },
        el('div', { class: 'sr-card-title' }, el('a', { href: card.url, text: card.title })),
        card.description ? el('div', { class: 'muted small', text: card.description }) : null,
        el('p', { text: card.extract }),
        el('div', { class: 'muted small' }, 'From ', el('a', { href: card.url, text: card.source })))));
  }

  function skeleton() {
    const box = el('div', { class: 'sr-skel', 'aria-hidden': 'true' });
    for (let i = 0; i < 4; i++) box.append(el('div', { class: 'sr-skel-row', style: { '--i': i } }, el('i', { class: 'w1' }), el('i', { class: 'w2' }), el('i', { class: 'w3' })));
    return box;
  }

  function renderEmpty() {
    clear(tabsBar);
    root.querySelector('.sr-page').append(el('div', { class: 'sr-hero' },
      el('div', { class: 'sr-hero-title', text: 'Search everything you know — and the web.' }),
      el('p', { class: 'muted', text: 'WIISB Search looks through the pages you visited (their full text), your bookmarks, history and open tabs first, then adds the web: its own index of the web (if you switch the crawler on), Bing and Wikipedia. Type above and press Enter. Press / anywhere to jump here.' })));
  }

  async function loadStats() {
    try { stats = (await api('search.local', { q: '' })).stats; others = []; renderFoot(); } catch { /* the footer just stays empty */ }
  }

  function renderFoot() {
    clear(foot);
    if (!stats) return;
    const line = el('div', { class: 'sr-facts' });
    line.append(el('span', {}, el('b', { class: 'sr-num', 'data-to': String(stats.indexed), text: '0' }), ' pages in your index'));
    line.append(el('span', { class: 'muted', text: stats.indexOn ? '· new pages are added as you browse' : '· indexing is off' }));
    if (stats.indexed > 0 && !stats.isPrivate) line.append(el('button', { class: 'btn ghost', type: 'button', text: 'Clear index', onclick: async () => {
      if (!(await confirm2('Clear the search index?', 'WIISB Search forgets the text of every page it saved. Your history and bookmarks are not touched.', 'Clear index'))) return;
      stats = await guard(() => api('search.index.clear')) || stats; renderFoot(); toast('Search index cleared.');
    } }));
    foot.append(line);
    if (stats.crawl) foot.append(crawlBox());
    if (others.length) foot.append(el('div', { class: 'sr-others' }, el('span', { class: 'muted', text: 'Also try: ' }), others.map((o) => el('a', { class: 'btn ghost', href: o.url, text: o.Name || o.name }))));
    foot.append(el('p', { class: 'muted small sr-privacy', text: stats.isPrivate
      ? 'Private window: this search and the pages you open are not saved or indexed.'
      : 'Your index stays on this PC, and so does WIISB Search\'s own web index: searching either sends nothing anywhere. Web results from Bing and Wikipedia send only your search words, with no cookies or account, and ads and tracking links are removed. Sign-in, mail and payment pages are never indexed.' }));
    for (const n of foot.querySelectorAll('.sr-num')) countUp(n);
  }

  // ---- WIISB Search's own web index: the crawler's status, and the few things you can do about it from here ----
  function num(v) { return Number(v || 0).toLocaleString(); }

  function crawlText(c) {
    if (!c.on) return num(c.pages) + ' pages in WIISB Search\'s own web index · crawler off';
    const counts = num(c.pages) + ' pages in WIISB Search\'s own web index · ' + num(c.queued) + ' waiting · ' + num(c.hosts) + ' sites';
    switch (c.state) {
      case 'starting': return counts + ' · starting soon';
      case 'crawling': return counts + (c.lastHost ? ' · last read ' + c.lastHost.replace(/^www\./, '') : ' · reading');
      case 'idle': return counts + ' · nothing left to read for now';
      case 'paused': return counts + ' · paused: ' + (c.reason || '');
      case 'full': return counts + ' · full (' + num(c.max) + ' pages)';
      case 'error': return counts + ' · ' + (c.reason || 'something went wrong');
      default: return counts;
    }
  }

  async function setCrawl(on) {
    const ok = await guard(() => api('settings.set', { key: 'search.crawl', value: on ? 'true' : 'false' }));
    if (ok === undefined) return;
    const c = await guard(() => api('search.crawl.status'));
    if (c) { stats.crawl = c; renderFoot(); }
  }

  function crawlBox() {
    const c = stats.crawl;
    const box = el('div', { class: 'sr-crawl' });
    crawlInfo = el('span', { class: 'muted', text: crawlText(c) });
    const line = el('div', { class: 'sr-facts' }, crawlInfo);
    box.append(line);
    if (stats.isPrivate) return box;

    if (!c.on) {
      line.append(el('button', { class: 'btn ghost', type: 'button', text: 'Turn on…', onclick: async () => {
        if (!(await confirm2('Build WIISB Search\'s own web index?',
          'While this is on, the browser reads public web pages in the background, one at a time and politely, and keeps their text on this PC so your results don\'t depend on Bing. It starts from your bookmarks, the sites you visit often, links on pages you read and sites you add. Websites will see requests from “WIISBROWSINGBot” from your internet connection, with no cookies and no sign-in, and their robots.txt rules are obeyed. It pauses in Gaming mode and when a proxy is set, and private windows never feed it. You can turn it off or clear it at any time.',
          'Turn on'))) return;
        await setCrawl(true);
      } }));
      return box;
    }

    line.append(el('button', { class: 'btn ghost', type: 'button', text: 'Turn off', onclick: () => setCrawl(false) }));
    const site = el('input', { type: 'text', placeholder: 'Add a site, e.g. example.com', 'aria-label': 'Site to add to the web index', spellcheck: 'false', autocomplete: 'off', style: { width: '240px' } });
    box.append(el('form', { class: 'sr-addsite', onsubmit: async (e) => {
      e.preventDefault();
      if (!site.value.trim()) return;
      const r = await guard(() => api('search.crawl.addSite', { site: site.value }));
      if (!r) return;
      toast(r.message);
      if (r.ok) { site.value = ''; if (r.status) { stats.crawl = r.status; crawlInfo.textContent = crawlText(r.status); } }
    } }, site, el('button', { class: 'btn ghost', type: 'submit', text: 'Add' })));
    return box;
  }


  function countUp(node) {
    const to = Number(node.dataset.to) || 0;
    if (!WB.anim || to < 2) { node.textContent = to.toLocaleString(); return; }
    const t0 = performance.now(), dur = 600 * WB.anim;
    const step = (t) => { const p = Math.min(1, (t - t0) / dur); node.textContent = Math.round(to * (1 - Math.pow(1 - p, 3))).toLocaleString(); if (p < 1) requestAnimationFrame(step); };
    requestAnimationFrame(step);
  }
};
