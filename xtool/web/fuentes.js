'use strict';
{
  const LOCAL_KEY = 'm2.fonts.local.v1';
  const GENERIC = [['sans-serif', uiText('Sans (del sistema)')], ['serif', uiText('Serif (del sistema)')], ['monospace', uiText('Monoespaciada')], ['cursive', uiText('Cursiva')], ['fantasy', uiText('Decorativa')]];
  const state = {local: [], uploaded: []};
  try { state.local = JSON.parse(localStorage.getItem(LOCAL_KEY) ?? '[]').filter((f) => typeof f === 'string'); } catch { state.local = []; }

  const database = new Promise((resolve) => {
    const request = indexedDB.open('taller-m2', 1);
    request.onupgradeneeded = () => request.result.createObjectStore('files');
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => resolve(null);
  });
  async function tx(mode, run) {
    const db = await database;
    if (!db) return null;
    return new Promise((resolve) => {
      const request = run(db.transaction('files', mode).objectStore('files'));
      request.onsuccess = () => resolve(request.result ?? null);
      request.onerror = () => resolve(null);
    });
  }
  const changed = () => window.dispatchEvent(new Event('fonts-changed'));

  async function register(family, buffer) {
    const face = new FontFace(family, buffer);
    await face.load();
    document.fonts.add(face);
    if (!state.uploaded.includes(family)) state.uploaded.push(family);
  }

  async function restoreUploaded() {
    const keys = await tx('readonly', (s) => s.getAllKeys());
    for (const key of keys ?? []) {
      if (typeof key !== 'string' || !key.startsWith('font:')) continue;
      const data = await tx('readonly', (s) => s.get(key));
      try { if (data?.buffer) await register(data.family, data.buffer); } catch { /* fuente dañada: se omite */ }
    }
    changed();
  }

  async function upload(file) {
    if (!/\.(ttf|otf|woff2?)$/i.test(file.name)) { alert(uiText('Usa un archivo .ttf, .otf, .woff o .woff2.')); return null; }
    if (file.size > 8 * 1024 * 1024) { alert(uiText('La fuente supera los 8 MB.')); return null; }
    const family = file.name.replace(/\.[^.]+$/, '').replace(/[^\w \-]/g, '').trim().slice(0, 40) || uiText('Fuente subida');
    try {
      const buffer = await file.arrayBuffer();
      await register(family, buffer.slice(0));
      await tx('readwrite', (s) => s.put({family, buffer}, `font:${family}`));
      changed();
      return family;
    } catch {
      alert(uiText('No pude leer esa fuente. Puede estar dañada o no ser compatible.'));
      return null;
    }
  }

  async function loadSystem() {
    if (!window.queryLocalFonts) {
      alert(uiText('Este navegador no deja listar las fuentes del sistema. Puedes subir un archivo de fuente.'));
      return false;
    }
    try {
      const fonts = await window.queryLocalFonts();
      state.local = [...new Set(fonts.map((f) => f.family))].sort((a, b) => a.localeCompare(b, 'es')).slice(0, 600);
      localStorage.setItem(LOCAL_KEY, JSON.stringify(state.local));
      changed();
      return true;
    } catch {
      alert(uiText('Sin permiso para ver las fuentes del sistema. Puedes concederlo en el navegador o subir un archivo.'));
      return false;
    }
  }

  function pickFile() {
    const input = Object.assign(document.createElement('input'), {type: 'file', accept: '.ttf,.otf,.woff,.woff2'});
    return new Promise((resolve) => {
      input.addEventListener('change', async () => resolve(input.files[0] ? await upload(input.files[0]) : null));
      input.addEventListener('cancel', () => resolve(null));
      input.click();
    });
  }

  window.fonts = {
    groups: () => [
      {label: uiText('Incluida'), fonts: [['Overpass', 'Overpass']]},
      {label: uiText('Genéricas'), fonts: GENERIC},
      ...(state.uploaded.length ? [{label: uiText('Subidas por ti'), fonts: state.uploaded.map((f) => [f, f])}] : []),
      ...(state.local.length ? [{label: uiText('Del sistema'), fonts: state.local.map((f) => [f, f])}] : []),
    ],
    loadSystem, pickFile, upload,
    ensure: (family) => document.fonts.load(`20px '${family}'`).catch(() => []),
  };
  restoreUploaded();
}
