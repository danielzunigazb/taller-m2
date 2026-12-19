'use strict';
{
  const storageKey = 'm2.notifications.v1';
  const limit = 200;
  const list = $('#notification-log'), empty = $('#notifications-empty');
  const dateFormat = new Intl.DateTimeFormat(uiLanguage, {dateStyle: 'short', timeStyle: 'medium'});
  const inlineNotices = new WeakMap();
  const lastState = new Map();

  function read() {
    try {
      const data = JSON.parse(localStorage.getItem(storageKey));
      return Array.isArray(data) ? data.filter((entry) =>
        typeof entry?.id === 'string' && typeof entry.source === 'string' &&
        typeof entry.text === 'string' && Number.isFinite(entry.time) &&
        Number.isFinite(new Date(entry.time).getTime())).slice(0, limit) : [];
    } catch {
      return [];
    }
  }
  let history = read();

  function render() {
    empty.hidden = history.length > 0;
    list.replaceChildren(...history.map((entry) => {
      const row = document.createElement('li');
      const time = document.createElement('time');
      const source = document.createElement('strong');
      const text = document.createElement('p');
      const date = new Date(entry.time);
      time.dateTime = date.toISOString();
      time.textContent = dateFormat.format(date);
      source.textContent = uiText(entry.source);
      if (entry.alert) row.dataset.tone = 'alert';
      const [title, ...detail] = entry.text.split(': ');
      text.textContent = detail.length ? `${uiText(title)}: ${uiText(detail.join(': '))}` : uiText(entry.text);
      if (text.textContent === entry.text) text.lang = entry.language ?? 'es';
      row.append(time, source, text);
      return row;
    }));
  }

  function record(source, text, {key = '', alert = false} = {}) {
    text = text?.trim();
    if (!text) return null;
    const last = lastState.get(source);
    if (key && last?.key === key && last.text === text) return last.id;
    const time = Date.now();
    const saved = read();
    const merged = new Map([...history, ...saved].map((entry) => [entry.id, entry]));
    history = [...merged.values()].sort((a, b) => b.time - a.time).slice(0, limit);
    const previous = history.find((entry) => entry.source === source);
    if (key && previous?.key === key &&
        (previous.text === text || ((previous.language ?? 'es') !== uiLanguage && previous.alert === alert))) {
      lastState.set(source, {...previous, text});
      return previous.id;
    }
    const id = `${time}-${Math.random().toString(36).slice(2)}`;
    const entry = {id, time, source, text, key, alert, language: uiLanguage};
    lastState.set(source, entry);
    history = [entry, ...history].slice(0, limit);
    try { localStorage.setItem(storageKey, JSON.stringify(history)); } catch { /* sigue disponible en esta pestaña */ }
    if (window.currentPage === 'notificaciones') render();
    return id;
  }

  function inline(node, source, {key = '', log = true} = {}) {
    const text = node.textContent.trim();
    if (!text) return;
    if (log) record(source, text, {key, alert: node.dataset.tone === 'alert'});
    let notice = inlineNotices.get(node);
    if (!notice) {
      const close = document.createElement('button');
      close.type = 'button';
      close.className = 'text-button notice-dismiss';
      close.textContent = uiText('Cerrar aviso');
      close.setAttribute('aria-label', uiText`Cerrar aviso de ${uiText(source)}`);
      const wrapper = document.createElement('div');
      wrapper.className = 'machine-notice';
      node.before(wrapper);
      wrapper.append(node, close);
      notice = {close, text: '', key: ''};
      inlineNotices.set(node, notice);
      close.addEventListener('click', () => {
        const next = wrapper.closest('.panel')?.querySelector('button:not(:disabled):not([hidden]):not(.notice-dismiss)');
        node.hidden = close.hidden = true;
        (next ?? $('#nav-notificaciones')).focus();
      });
      new MutationObserver(() => {
        if (node.textContent.trim() !== notice.text) reset(node);
      }).observe(node, {childList: true, characterData: true, subtree: true});
    }
    if (key && notice.key === key && notice.text === text) return;
    notice.text = text;
    notice.key = key;
    node.hidden = notice.close.hidden = false;
  }

  function reset(node) {
    const notice = inlineNotices.get(node);
    if (!notice) return;
    notice.text = notice.key = '';
    node.hidden = false;
    notice.close.hidden = true;
  }

  window.machineNotices = {record, inline, reset};
  window.addEventListener('section', () => { if (window.currentPage === 'notificaciones') render(); });
  window.addEventListener('storage', (e) => {
    if (e.key !== storageKey) return;
    history = read();
    if (window.currentPage === 'notificaciones') render();
  });
}
