'use strict';
{
  const MAX_PROJECTS = 6;
  const KEY = 'm2.projects.v2', ACTIVE = 'm2.active.v2';
  const tabs = $('#project-tabs');
  const dateFormat = new Intl.DateTimeFormat(uiLanguage, {dateStyle: 'medium', timeStyle: 'short'});
  let projects = [];
  const restored = localStorage.getItem(ACTIVE) || '';
  let active = '';
  let loading = false, adding = false, saveTimer = 0;
  let revision = 0, savedRevision = 0, saveFailed = false;
  const saveError = uiText('No se pudo guardar. Vuelve a intentar o exporta el proyecto.');
  try { projects = JSON.parse(localStorage.getItem(KEY) ?? '[]').filter((p) => p && typeof p.id === 'string'); } catch { projects = []; }

  // ---- documentos en IndexedDB (imágenes incluidas)
  const database = new Promise((resolve) => {
    const request = indexedDB.open('taller-m2', 1);
    request.onupgradeneeded = () => request.result.createObjectStore('files');
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => resolve(null);
  });
  async function store(mode, run) {
    const db = await database;
    if (!db) return null;
    return new Promise((resolve) => {
      try {
        const transaction = db.transaction('files', mode);
        const request = run(transaction.objectStore('files'));
        transaction.oncomplete = () => resolve(request.result ?? null);
        transaction.onabort = () => resolve(null);
      } catch { resolve(null); }
    });
  }
  const putDoc = (id, doc) => store('readwrite', (s) => s.put(doc, `doc:${id}`));
  const getDoc = (id) => store('readonly', (s) => s.get(`doc:${id}`));
  const dropDoc = (id) => store('readwrite', (s) => s.delete(`doc:${id}`));

  const current = () => projects.find((p) => p.id === active);
  const busyLaser = () => Boolean(window.laserController?.active());
  const persist = () => { localStorage.setItem(KEY, JSON.stringify(projects)); localStorage.setItem(ACTIVE, active); };

  function renderState(text) {
    const project = current();
    $('#project-title').textContent = project ? project.name : uiText('Proyecto');
    $('#project-state').textContent = project ? `${text} · ${dateFormat.format(project.updated)}` : '';
  }

  function renderSaveState() {
    renderState(saveFailed ? saveError : revision !== savedRevision ? uiText('Guardando…') : uiText('Guardado'));
  }

  async function saveNow() {
    const project = current();
    if (!project || revision === savedRevision) return true;
    const savingRevision = revision;
    const doc = window.editor.getDoc();
    const count = doc.objs.length;
    if (await putDoc(project.id, doc) === null) {
      saveFailed = true;
      renderSaveState();
      return false;
    }
    try {
      project.updated = Date.now();
      project.count = count;
      persist();
    } catch {
      saveFailed = true;
      renderSaveState();
      return false;
    }
    savedRevision = savingRevision;
    saveFailed = false;
    renderSaveState();
    renderHome();
    return revision === savedRevision;
  }
  window.saveProjectBeforeReload = async () => {
    if (loading) return false;
    if (!current()) return true;
    clearTimeout(saveTimer);
    return saveNow();
  };
  window.editor.onSave(() => {
    if (!current()) return;
    revision++;
    saveFailed = false;
    clearTimeout(saveTimer);
    renderSaveState();
    saveTimer = setTimeout(saveNow, 400);
  });

  async function open(id, navigate = true) {
    const project = projects.find((p) => p.id === id);
    if (!project || loading) return false;
    if (busyLaser()) {
      // Con un trabajo activo solo se puede volver al proyecto que lo lanzó, y se va directo a su seguimiento.
      if (id === active) { location.hash = '#diseno'; return true; }
      alert(uiText`Hay un trabajo láser activo en «${current()?.name ?? uiText('otro proyecto')}». Termínalo o páralo antes de abrir «${project.name}».`);
      return false;
    }
    loading = true;
    try {
      if (id !== active) {
        clearTimeout(saveTimer);
        if (!await saveNow()) {
          alert(saveFailed ? saveError : uiText('Espera a que se guarden los cambios antes de abrir otro proyecto.'));
          return false;
        }
        const doc = await getDoc(id);
        if (!doc) {
          alert(uiText('No se pudo abrir el proyecto guardado.'));
          return false;
        }
        if (revision !== savedRevision || busyLaser()) return false;
        try { localStorage.setItem(ACTIVE, id); }
        catch { alert(uiText('No se pudo abrir el proyecto guardado.')); return false; }
        active = id;
        window.editor.setDoc(doc);
      }
    } finally {
      loading = false;
    }
    if (navigate) {
      if (!['#editor', '#diseno'].includes(location.hash)) location.hash = '#editor';
      else window.dispatchEvent(new Event('section'));
    }
    renderSaveState();
    renderTabs();
    return true;
  }

  async function add(name, doc) {
    if (loading || adding) return null;
    if (projects.length >= MAX_PROJECTS) { alert(uiText`Puedes tener como máximo ${MAX_PROJECTS} proyectos abiertos. Cierra uno para crear otro.`); return null; }
    if (busyLaser()) { alert(uiText('Hay un trabajo láser activo. Termínalo o páralo antes de crear otro proyecto.')); return null; }
    adding = true;
    try {
      if (!await saveNow()) {
        alert(saveFailed ? saveError : uiText('Espera a que se guarden los cambios antes de abrir otro proyecto.'));
        return null;
      }
      const project = {id: crypto.randomUUID(), name: (name || uiText`Proyecto ${projects.length + 1}`).slice(0, 60), updated: Date.now(), count: doc?.objs?.length ?? 0};
      if (await putDoc(project.id, doc ?? {v: 1, objs: []}) === null) {
        alert(saveError);
        return null;
      }
      projects.push(project);
      try { localStorage.setItem(KEY, JSON.stringify(projects)); }
      catch {
        projects.pop();
        await dropDoc(project.id);
        alert(saveError);
        return null;
      }
      return await open(project.id) ? project : null;
    } finally {
      adding = false;
    }
  }

  function startNew() {
    if (projects.length >= MAX_PROJECTS) { alert(uiText`Puedes tener como máximo ${MAX_PROJECTS} proyectos abiertos. Cierra uno para crear otro.`); return; }
    if (busyLaser()) { alert(uiText('Hay un trabajo láser activo. Termínalo o páralo antes de crear otro proyecto.')); return; }
    location.hash = '#nuevo';
  }
  window.addProject = (...args) => add(...args);

  function remove(id) {
    const project = projects.find((p) => p.id === id);
    if (!project || loading || busyLaser() || !confirm(uiText`¿Eliminar «${project.name}»? Se borra también todo su contenido guardado.`)) return;
    projects = projects.filter((p) => p.id !== id);
    dropDoc(id);
    if (active === id) {
      clearTimeout(saveTimer);
      active = '';
      savedRevision = revision;
      saveFailed = false;
      location.hash = '#inicio';
    }
    persist();
    renderTabs();
    renderHome();
  }

  function rename(id) {
    const project = projects.find((p) => p.id === id);
    const name = project && prompt(uiText('Nombre del proyecto'), project.name);
    if (!name || !name.trim()) return;
    project.name = name.trim().slice(0, 60);
    persist();
    renderTabs();
    renderHome();
    renderSaveState();
  }

  async function saveAs() {
    const project = current();
    if (!project) return;
    const name = prompt(uiText('Nombre de la copia'), `${project.name} (copia)`);
    if (!name?.trim()) return;
    if (!await saveNow()) return;
    await add(name.trim(), JSON.parse(JSON.stringify(window.editor.getDoc())));
  }

  function exportProject() {
    const project = current();
    if (!project) return;
    const data = JSON.stringify({format: 'taller-m2-project', version: 1, name: project.name, doc: window.editor.getDoc()});
    const a = Object.assign(document.createElement('a'), {href: URL.createObjectURL(new Blob([data], {type: 'application/json'})), download: `${project.name.replace(/[^\w\- áéíóúñ]/gi, '').trim() || 'proyecto'}.m2p`});
    document.body.append(a);
    a.click();
    setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 500);
  }

  async function openFile(file) {
    if (/\.m2p$/i.test(file.name)) {
      try {
        const data = JSON.parse(await file.text());
        if (data.format !== 'taller-m2-project' || !Array.isArray(data.doc?.objs)) throw new Error();
        await add(String(data.name ?? file.name.replace(/\.m2p$/i, '')), data.doc);
      } catch { alert(uiText('El archivo no es un proyecto de Taller M2.')); }
      return;
    }
    if (!/\.(svg|png|jpe?g)$/i.test(file.name)) { alert(uiText('Formato no admitido. Usa SVG, PNG, JPG o un proyecto .m2p.')); return; }
    if (await add(file.name.replace(/\.[^.]+$/, ''))) await window.editor.helpers.importFile(file);
  }

  function tab(label, selected, onSelect, extras = []) {
    const wrap = document.createElement('div');
    wrap.className = 'tab';
    if (selected) wrap.setAttribute('aria-current', 'page');
    const button = document.createElement('button');
    button.type = 'button';
    button.setAttribute('role', 'tab');
    button.setAttribute('aria-selected', String(selected));
    button.textContent = label;
    button.addEventListener('click', onSelect);
    wrap.append(button, ...extras);
    return wrap;
  }

  function renderTabs() {
    const onProject = ['editor', 'diseno'].includes(window.currentPage);
    const home = tab(uiText('Inicio'), window.currentPage === 'inicio', () => { location.hash = '#inicio'; });
    home.classList.add('tab-home');
    const items = projects.map((project) => {
      const close = document.createElement('button');
      close.type = 'button';
      close.className = 'tab-close';
      close.setAttribute('aria-label', uiText`Cerrar y eliminar ${project.name}`);
      close.textContent = '×';
      close.addEventListener('click', () => remove(project.id));
      const element = tab(project.name, onProject && project.id === active, () => open(project.id), [close]);
      if (busyLaser() && project.id === active) { element.classList.add('tab-running'); element.title = uiText('Trabajo en curso: pulsa para ver el seguimiento'); }
      element.querySelector('[role=tab]').title = uiText('Doble clic para renombrar');
      element.addEventListener('dblclick', () => rename(project.id));
      return element;
    });
    const plus = document.createElement('button');
    plus.type = 'button';
    plus.className = 'tab-plus';
    plus.setAttribute('aria-label', uiText('Nuevo proyecto'));
    plus.textContent = '+';
    plus.disabled = projects.length >= MAX_PROJECTS;
    plus.title = plus.disabled ? uiText('Máximo de 6 proyectos abiertos') : uiText('Nuevo proyecto');
    plus.addEventListener('click', startNew);
    tabs.replaceChildren(home, ...items, plus);
  }

  function renderHome() {
    const list = $('#recent-list');
    list.replaceChildren(...[...projects].sort((a, b) => b.updated - a.updated).map((project) => {
      const item = document.createElement('li');
      const openButton = document.createElement('button');
      openButton.type = 'button';
      openButton.className = 'recent-open';
      const title = document.createElement('strong');
      title.textContent = project.name;
      const detail = document.createElement('span');
      detail.textContent = `${project.count ?? 0} ${project.count === 1 ? 'objeto' : 'objetos'} · ${dateFormat.format(project.updated)}`;
      openButton.append(title, detail);
      openButton.addEventListener('click', () => open(project.id));
      const del = document.createElement('button');
      del.type = 'button';
      del.className = 'text-button';
      del.textContent = uiText('Eliminar');
      del.addEventListener('click', () => remove(project.id));
      item.append(openButton, del);
      return item;
    }));
    $('#recent-empty').hidden = projects.length > 0;
  }

  $('#template-grid').replaceChildren(...(window.TEMPLATES ?? []).map((t) => {
    const button = document.createElement('button');
    button.type = 'button';
    button.className = 'quick';
    const title = document.createElement('strong'), text = document.createElement('span');
    title.textContent = t.name;
    text.textContent = t.desc;
    button.append(title, text);
    button.addEventListener('click', () => add(t.name, {v: 1, objs: t.build()}));
    return button;
  }));
  $('#project-rename').addEventListener('click', () => active && rename(active));
  $('#ed-saveas').addEventListener('click', saveAs);
  $('#ed-export-project').addEventListener('click', exportProject);
  $('#quick-new').addEventListener('click', startNew);
  $('#quick-open').addEventListener('change', (event) => {
    const file = event.target.files[0];
    event.target.value = '';
    if (file) openFile(file);
  });
  window.addEventListener('laser-state', renderTabs);
  window.addEventListener('section', () => {
    const page = window.currentPage;
    if ((page === 'editor' || page === 'diseno') && !current() && !loading) { location.hash = '#inicio'; return; }
    renderTabs();
    if (page === 'inicio') renderHome();
    if (page === 'editor') renderSaveState();
  });
  window.addEventListener('beforeunload', (event) => {
    if (!current() || revision === savedRevision) return;
    event.preventDefault();
    event.returnValue = '';
  });

  renderHome();
  renderTabs();
  const onEditor = () => ['#editor', '#diseno'].includes(location.hash);
  open(restored, onEditor()).then((opened) => {
    if (!opened && onEditor() && !current()) location.hash = '#inicio';
  });
}
