'use strict';

// ============================ Import from another browser ============================

WB.pages.import = async function (root, ctx) {
  const page = el('div', { class: 'page' }, el('h1', { text: 'Import from another browser' }),
    el('p', { class: 'lead', text: 'Copy bookmarks and history from the browsers on this PC. Nothing in the other browser is changed, and nothing is sent anywhere.' }));
  root.append(page);
  const sources = await api('import.detect');

  if (!sources.length) {
    page.append(el('div', { class: 'empty', text: 'No other browser was found on this PC. You can still import a bookmarks file below.' }));
  } else {
    const picks = sources.map((s) => {
      const box = el('input', { type: 'checkbox', checked: true, 'aria-label': s.browser + ' ' + s.profile });
      const has = [s.bookmarks ? 'bookmarks' : null, s.history ? 'history' : null].filter(Boolean).join(' and ');
      return { id: s.id, box, row: el('label', { class: 'item' }, box, favicon('', s.browser), el('div', { class: 'grow' }, el('div', { class: 'title', text: s.browser }), el('div', { class: 'sub', text: s.profile + ' — ' + has }))) };
    });
    const marks = el('input', { type: 'checkbox', checked: true }), history = el('input', { type: 'checkbox', checked: true });
    const result = el('div');
    const go = el('button', { class: 'btn accent', text: 'Import' });
    go.onclick = async () => {
      const ids = picks.filter((p) => p.box.checked).map((p) => p.id);
      if (!ids.length || (!marks.checked && !history.checked)) { toast('Pick a browser, and bookmarks or history.'); return; }
      go.disabled = true; go.textContent = 'Importing…';
      const done = await guard(() => api('import.run', { ids, bookmarks: marks.checked, history: history.checked }));
      go.disabled = false; go.textContent = 'Import';
      if (!done) return;
      clear(result).append(el('div', { class: 'card' }, done.map((r) => el('div', { class: 'setting' }, el('div', { class: 'what' }, el('b', { text: r.name }),
        el('div', { text: r.error || (r.bookmarks + ' new bookmarks, ' + r.history + ' new history entries') }))))),
        el('p', { class: 'muted small', text: 'Bookmarks are in folders named "Imported from …". Press Ctrl+Shift+O to see them.' }));
    };
    page.append(el('div', { class: 'card' }, el('div', { class: 'list' }, picks.map((p) => p.row)),
      el('div', { class: 'toolbar', style: { marginTop: '14px', marginBottom: '0' } }, el('label', { class: 'row' }, marks, 'Bookmarks'), el('label', { class: 'row' }, history, 'History'), el('span', { class: 'right' }, go))), result);
  }

  page.append(el('h2', { text: 'From a file' }),
    el('p', { class: 'muted', text: 'Every browser can save its bookmarks as an HTML file.' }),
    el('button', { class: 'btn', text: 'Choose a bookmarks file…', onclick: async () => { const r = await guard(() => api('bookmarks.import')); if (r) toast(`Imported ${r.added} bookmarks (${r.skipped} skipped).`); } }),
    el('h2', { text: 'Passwords' }),
    el('p', { class: 'muted', text: 'Passwords and sign-ins are not copied: other browsers lock them so that only they can read them. Sign in once here and WIISB will remember it.' }));
};
