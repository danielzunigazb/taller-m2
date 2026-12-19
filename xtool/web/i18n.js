'use strict';

const uiLanguage = (() => {
  try { return localStorage.getItem('m2.language') === 'en' ? 'en' : 'es'; }
  catch { return 'es'; }
})();

// Spanish is the source language. Numbered slots keep inserted values separate from copy.
function uiText(text, ...values) {
  if (Array.isArray(text)) text = text.map((part, i) => i ? `{${i - 1}}${part}` : part).join('');
  if (typeof text !== 'string') return text;
  const translation = uiLanguage === 'en' && Object.hasOwn(englishMessages, text) ? englishMessages[text] : text;
  return values.length ? translation.replace(/\{(\d+)\}/g, (_, i) => values[i]) : translation;
}

{
  document.documentElement.lang = uiLanguage;
  if (uiLanguage === 'en') {
    const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
    while (walker.nextNode()) {
      const node = walker.currentNode;
      const text = node.data.trim();
      const translated = uiText(text);
      if (text !== translated) node.data = node.data.replace(text, () => translated);
    }
    for (const element of document.querySelectorAll('[aria-label], [alt], [placeholder], [title]')) {
      for (const attribute of ['aria-label', 'alt', 'placeholder', 'title']) {
        if (element.hasAttribute(attribute)) element.setAttribute(attribute, uiText(element.getAttribute(attribute)));
      }
    }
  }

  const select = document.querySelector('#language');
  const busy = () => window.laserController?.busy() || !document.querySelector('#maintenance-bar').hidden;
  select.value = uiLanguage;
  select.addEventListener('change', async () => {
    if (select.value === uiLanguage) return;
    if (busy()) {
      select.value = uiLanguage;
      alert(uiText('Cambia el idioma cuando termine el trabajo o el mantenimiento.'));
      return;
    }
    if (['nuevo', 'editor', 'diseno', 'mesa'].includes(window.currentPage) &&
        !confirm(uiText('Cambiar el idioma recarga la página. Se conserva el proyecto guardado, pero se pierde la preparación en curso. ¿Continuar?'))) {
      select.value = uiLanguage;
      return;
    }
    select.disabled = true;
    try {
      if (await window.saveProjectBeforeReload?.() === false) {
        alert(uiText('No pude guardar el proyecto. El idioma no ha cambiado.'));
        return;
      }
      if (busy()) return;
      localStorage.setItem('m2.language', select.value);
      location.reload();
    } catch {
      alert(uiText('El navegador no permite guardar el idioma.'));
    } finally {
      select.value = uiLanguage;
      select.disabled = false;
    }
  });
}
