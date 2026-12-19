'use strict';
{
  const STEPS = [uiText('Foto'), uiText('Superficie'), uiText('Objetivo'), 'Material', uiText('Listo')];
  const body = $('#wz-body'), svg = $('#wz-svg'), photo = $('#wz-photo'), note = $('#wz-note');
  const next = $('#wz-next'), back = $('#wz-back');
  const GOALS = {
    engrave: {label: uiText('Grabar'), text: uiText('Marca dibujos, texto o imágenes sin atravesar la pieza.'), modes: ['engrave']},
    cut: {label: uiText('Cortar'), text: uiText('Atraviesa la pieza siguiendo contornos.'), modes: ['cut']},
    both: {label: uiText('Grabar y cortar'), text: uiText('Graba primero y corta el contorno al final.'), modes: ['engrave', 'cut']},
    color: {label: uiText('Imprimir a color'), text: uiText('Imprime una imagen con el módulo de tinta.'), modes: []},
  };
  const mk = (tag, attrs = {}, ...kids) => {
    const node = document.createElement(tag);
    for (const [k, v] of Object.entries(attrs)) {
      if (k === 'class') node.className = v;
      else if (k === 'style') node.style.cssText = v;
      else if (k.startsWith('on')) node.addEventListener(k.slice(2), v);
      else if (v === true) node.setAttribute(k, '');
      else if (v !== false && v != null) node.setAttribute(k, v);
    }
    node.append(...kids);
    return node;
  };
  const fresh = () => ({step: 0, data: null, capture: '', mask: null, found: null, tone: null, toneLabel: '', head: undefined, goal: null, material: null, busy: false, error: ''});
  let wz = fresh();

  // ---------------------------------------------------------------- foto
  function sleep(ms) { return new Promise((r) => setTimeout(r, ms)); }
  async function takePhoto() {
    const button = $('#design-photo-button');
    if (button.disabled) { wz.error = uiText('La cámara está ocupada. Cierra el vídeo o termina el trabajo activo.'); return; }
    const before = $('#design-photo').getAttribute('src');
    wz.busy = true; wz.error = ''; render();
    button.click();
    let sawBusy = false;
    for (let i = 0; i < 700; i++) {
      await sleep(150);
      if (button.disabled) sawBusy = true;
      else if (sawBusy || i > 6) break;
    }
    const img = $('#design-photo'), src = img.getAttribute('src');
    if (!src || src === before || img.hidden) {
      wz.busy = false;
      wz.error = $('#design-notice').textContent || uiText('No pude tomar la foto. Comprueba el USB y la tapa.');
      render();
      return;
    }
    const capture = img.dataset.capture;
    await img.decode().catch(() => {});
    const canvas = mk('canvas', {width: 864, height: 678});
    canvas.getContext('2d').drawImage(img, 0, 0, 864, 678);
    wz.data = canvas.toDataURL('image/jpeg', 0.85);
    wz.capture = capture ?? '';
    wz.mask = null; wz.found = null; wz.tone = null;
    wz.busy = false;
    render();
  }

  // ---------------------------------------------------------------- superficie
  function rectCorners(m) {
    const a = m.angle * Math.PI / 180, c = Math.cos(a), s = Math.sin(a);
    return [[-1, -1], [1, -1], [1, 1], [-1, 1]].map(([sx, sy]) => [m.cx + sx * m.w / 2 * c - sy * m.h / 2 * s, m.cy + sx * m.w / 2 * s + sy * m.h / 2 * c]);
  }
  const defaultMask = () => [[116, 100], [316, 100], [316, 240], [116, 240]];
  async function detect() {
    wz.busy = true; wz.error = ''; render();
    try {
      const response = await fetch('/api/surface', {method: 'POST', headers: {'X-Mesa': 'foto', 'X-Mesa-Captura': wz.capture}});
      if (!response.ok) throw new Error(uiText(await response.text()));
      const result = await response.json();
      if (result.found) {
        wz.found = result;
        wz.mask = rectCorners(result).map(([x, y]) => [Math.min(432, Math.max(0, x)), Math.min(339, Math.max(0, y))]);
      } else {
        wz.found = null;
        wz.mask ??= defaultMask();
        wz.error = uiText`${uiText(result.reason) || uiText('No distingo la pieza.')} Ajusta la máscara a mano.`;
      }
    } catch (error) {
      wz.found = null;
      wz.mask ??= defaultMask();
      wz.error = uiText`${error.message || uiText('No pude analizar la superficie.')} Ajusta la máscara a mano.`;
    }
    wz.busy = false;
    measureTone();
    render();
  }

  function inPolygon(p, poly) {
    let inside = false;
    for (let i = 0, j = poly.length - 1; i < poly.length; j = i++) {
      const [xi, yi] = poly[i], [xj, yj] = poly[j];
      if ((yi > p[1]) !== (yj > p[1]) && p[0] < (xj - xi) * (p[1] - yi) / (yj - yi) + xi) inside = !inside;
    }
    return inside;
  }
  // Solo describo el tono medio dentro de la máscara; no puedo saber de qué material es.
  function measureTone() {
    if (!wz.mask || !photo.complete || !photo.naturalWidth) return;
    const canvas = mk('canvas', {width: 864, height: 678});
    const ctx = canvas.getContext('2d', {willReadFrequently: true});
    ctx.drawImage(photo, 0, 0, 864, 678);
    const px = ctx.getImageData(0, 0, 864, 678).data;
    let r = 0, g = 0, b = 0, n = 0;
    for (let y = 0; y < 678; y += 5) for (let x = 0; x < 864; x += 5) {
      if (!inPolygon([x / 2, y / 2], wz.mask)) continue;
      const i = (y * 864 + x) * 4;
      r += px[i]; g += px[i + 1]; b += px[i + 2]; n++;
    }
    if (!n) { wz.tone = null; return; }
    [r, g, b] = [r / n, g / n, b / n];
    const lum = (0.299 * r + 0.587 * g + 0.114 * b) / 255, warm = r - b;
    wz.tone = `#${[r, g, b].map((v) => Math.round(v).toString(16).padStart(2, '0')).join('')}`;
    wz.lum = lum; wz.warm = warm;
    wz.toneLabel = lum > 0.72 ? 'clara' : lum < 0.3 ? 'oscura' : warm > 28 ? uiText('cálida, de tipo madera o cartón') : 'media';
  }

  function drawMask() {
    const poly = wz.mask ? 'M' + wz.mask.map((p) => `${p[0].toFixed(1)} ${p[1].toFixed(1)}`).join('L') + 'Z' : '';
    $('#wz-mask').setAttribute('points', wz.mask ? wz.mask.map((p) => p.join(',')).join(' ') : '');
    $('#wz-dim').setAttribute('d', wz.mask ? `M0 0H432V339H0Z${poly}` : '');
    const handles = $('#wz-handles');
    handles.replaceChildren(...(wz.step === 1 && wz.mask ? wz.mask.map((p, i) => {
      const c = document.createElementNS('http://www.w3.org/2000/svg', 'circle');
      c.setAttribute('cx', p[0]); c.setAttribute('cy', p[1]); c.setAttribute('r', 4.5);
      c.setAttribute('class', 'wz-handle'); c.dataset.i = i;
      return c;
    }) : []));
  }
  let dragging = null;
  svg.addEventListener('pointerdown', (e) => {
    const handle = e.target.closest?.('.wz-handle');
    if (!handle || wz.step !== 1) return;
    dragging = Number(handle.dataset.i);
    svg.setPointerCapture(e.pointerId);
  });
  svg.addEventListener('pointermove', (e) => {
    if (dragging == null) return;
    const p = new DOMPoint(e.clientX, e.clientY).matrixTransform(svg.getScreenCTM().inverse());
    wz.mask[dragging] = [Math.min(432, Math.max(0, p.x)), Math.min(339, Math.max(0, p.y))];
    drawMask();
  });
  svg.addEventListener('pointerup', () => { if (dragging != null) { dragging = null; measureTone(); render(); } });

  // ---------------------------------------------------------------- recomendaciones y materiales
  async function readHead() {
    try {
      const response = await fetch('/api/machine');
      if (!response.ok) throw new Error();
      const status = await response.json();
      wz.head = status.head?.type ?? null;
    } catch { wz.head = null; }
    render();
  }
  const laser = () => typeof wz.head === 'string' && wz.head.startsWith('LASER_');
  const printer = () => wz.head === 'PRINT';
  function surfaceFacts() {
    const m = wz.mask;
    if (!m) return null;
    const xs = m.map((p) => p[0]), ys = m.map((p) => p[1]);
    return {w: Math.max(...xs) - Math.min(...xs), h: Math.max(...ys) - Math.min(...ys)};
  }
  function recommend() {
    const f = surfaceFacts(), reasons = [];
    let goal = null;
    if (printer()) { goal = 'color'; reasons.push(uiText('Hay instalado el módulo de color: lo habitual es imprimir.')); }
    else if (laser()) {
      if (wz.toneLabel === 'clara') { goal = 'cut'; reasons.push(uiText('Tono claro (papel o cartulina): corta con poca energía; el grabado se verá poco.')); }
      else if (wz.toneLabel === 'oscura') { goal = 'engrave'; reasons.push(uiText('Superficie oscura: el grabado con láser azul puede tener poco contraste. Prueba antes.')); }
      else { goal = 'both'; reasons.push(uiText('Tono cálido o medio: admite grabar y cortar el contorno.')); }
      if (f && f.w <= 110 && f.h <= 110) { goal = goal === 'cut' ? 'cut' : 'both'; reasons.push(uiText('Pieza pequeña: encaja con llaveros, etiquetas o posavasos (plantillas en Inicio).')); }
    } else reasons.push(uiText('No pude confirmar el cabezal instalado; elige según lo que tengas puesto.'));
    if (f && f.w >= 180 && f.h >= 120) reasons.push(uiText('Superficie grande: sirve para varias piezas. «Dividir hoja» en Inicio corta una cuadrícula.'));
    return {goal, reasons};
  }
  function materials() {
    const modes = GOALS[wz.goal]?.modes ?? [];
    const all = [...(window.BUILTIN_MATERIALS ?? []), ...(JSON.parse(localStorage.getItem('m2.presets.v1') ?? '[]'))];
    const byName = new Map();
    for (const m of all.filter((x) => modes.includes(x.mode))) {
      if (!byName.has(m.name)) byName.set(m.name, {name: m.name, ref: Boolean(m.ref), note: m.note, entries: {}});
      byName.get(m.name).entries[m.mode] = {power: m.power, speed: m.speed, passes: m.passes};
    }
    return [...byName.values()];
  }
  const suggestedMaterial = () => wz.toneLabel === 'clara' ? uiText('Papel (hoja suelta)') : wz.toneLabel?.startsWith('cálida') ? uiText('Madera 3 mm') : null;

  // ---------------------------------------------------------------- pasos
  function card(title, text, pressed, onclick, {tag, disabled} = {}) {
    const el = mk('button', {type: 'button', class: 'wz-card', 'aria-pressed': String(Boolean(pressed)), onclick, disabled: Boolean(disabled)}, mk('strong', {}, title), mk('span', {}, text));
    if (tag) el.firstChild.append(mk('span', {class: 'wz-tag'}, tag));
    return el;
  }

  function render() {
    $('#wz-steps').replaceChildren(...STEPS.map((label, i) => mk('li', {class: i < wz.step ? 'done' : '', 'aria-current': i === wz.step ? 'step' : null}, `${i + 1}. ${label}`)));
    const titles = [uiText('1. Foto de la mesa'), uiText('2. Superficie reconocida'), uiText('3. ¿Qué vas a hacer?'), uiText('4. Material y ajustes'), uiText('5. Todo listo')];
    $('#wz-title').textContent = titles[wz.step];
    photo.hidden = !wz.data; if (wz.data && photo.getAttribute('src') !== wz.data) photo.src = wz.data;
    $('#wz-empty').hidden = Boolean(wz.data);
    svg.toggleAttribute('hidden', !wz.data || wz.step === 0);
    drawMask();
    note.textContent = wz.step === 1 && wz.mask ? uiText('Arrastra las esquinas amarillas hasta que la máscara cubra exactamente tu pieza.') : '';
    const kids = [];
    if (wz.error) kids.push(mk('p', {class: 'notice', 'data-tone': 'error', role: 'alert'}, wz.error));
    let valid = false, label = uiText('Siguiente');

    if (wz.step === 0) {
      $('#wz-desc').textContent = uiText('Coloca la pieza, cierra la tapa y toma una foto cenital.');
      kids.push(mk('button', {type: 'button', class: 'secondary', disabled: wz.busy, onclick: takePhoto}, wz.busy ? uiText('Tomando la foto…') : wz.data ? uiText('Tomar otra foto') : uiText('Tomar foto de la mesa')));
      kids.push(mk('p', {class: 'machine-note'}, uiText('Se enciende la luz de la mesa un momento. No se mueve nada.')));
      valid = Boolean(wz.data) && !wz.busy;
    } else if (wz.step === 1) {
      $('#wz-desc').textContent = uiText('Propongo una máscara; tú la corriges. Lo que queda fuera se atenúa.');
      kids.push(mk('button', {type: 'button', class: 'secondary', disabled: wz.busy, onclick: detect}, wz.busy ? uiText('Analizando…') : wz.mask ? uiText('Reconocer de nuevo') : uiText('Reconocer superficie')));
      kids.push(mk('button', {type: 'button', class: 'text-button', onclick: () => { wz.mask = defaultMask(); measureTone(); render(); }}, uiText('Marcar yo las esquinas')));
      const f = surfaceFacts();
      if (f) kids.push(mk('p', {}, uiText`Máscara de ${Math.round(f.w)} × ${Math.round(f.h)} mm.`));
      if (wz.tone) kids.push(mk('p', {class: 'machine-note'}, mk('span', {class: 'wz-swatch', style: `background:${wz.tone}`}), uiText`Tono ${wz.toneLabel}. Solo describo el color; no puedo saber de qué material es.`));
      label = uiText('La máscara es correcta');
      valid = Boolean(wz.mask) && !wz.busy;
    } else if (wz.step === 2) {
      $('#wz-desc').textContent = uiText('Según lo que veo y lo que tienes puesto, esto te recomiendo.');
      if (wz.head === undefined) { readHead(); wz.head = null; }
      const rec = recommend();
      kids.push(mk('ul', {class: 'wz-reco'}, ...rec.reasons.map((t) => mk('li', {}, t))));
      kids.push(mk('div', {class: 'wz-cards'}, ...Object.entries(GOALS).map(([id, g]) => {
        const off = id === 'color' ? !printer() && wz.head !== null : id !== 'color' && printer();
        const why = id === 'color' ? uiText('Ahora no veo el módulo de color; cámbialo para imprimir.') : uiText('Ahora veo el módulo de color, no el láser.');
        return card(g.label, off ? why : g.text, wz.goal === id, () => { wz.goal = id; wz.material = null; render(); }, {tag: rec.goal === id ? uiText('Recomendado') : '', disabled: off});
      })));
      valid = Boolean(wz.goal);
    } else if (wz.step === 3) {
      const mats = materials();
      $('#wz-desc').textContent = wz.goal === 'color' ? uiText('El color usa los parámetros calibrados del módulo.') : uiText('Elige un material para precargar potencia, rapidez y pasadas. Siempre se ajustan después.');
      if (wz.goal === 'color') kids.push(mk('p', {class: 'machine-note'}, uiText('No hay ajustes que elegir aquí. Revisarás el cartucho y la tapa antes de preparar.')));
      else {
        const sug = suggestedMaterial();
        kids.push(mk('div', {class: 'wz-cards'},
          ...mats.map((m) => card(m.name, `${Object.entries(m.entries).map(([mode, v]) => uiText`${mode === 'cut' ? uiText('Corte') : uiText('Grabado')} ${v.power} % · ${v.speed} mm/s · ${v.passes}×`).join(' | ')}${m.ref ? uiText(' — probado en esta M2') : ''}${m.note ? `. ${m.note}` : ''}`, wz.material?.name === m.name, () => { wz.material = m; render(); }, {tag: sug === m.name ? uiText('Sugerido por el tono') : ''})),
          card(uiText('Los ajustaré a mano'), uiText('Empiezas con valores prudentes y los cambias en el editor.'), wz.material === false, () => { wz.material = false; render(); })));
        kids.push(mk('p', {class: 'machine-note'}, uiText('Son referencias, no garantías: prueba siempre en un sobrante antes de cortar la pieza.')));
      }
      valid = wz.goal === 'color' || wz.material !== null;
    } else {
      $('#wz-desc').textContent = uiText('Abro el editor con tu foto, la máscara y estos ajustes.');
      const g = GOALS[wz.goal];
      kids.push(mk('ul', {class: 'wz-reco'},
        mk('li', {}, uiText`Objetivo: ${g.label}.`),
        mk('li', {}, wz.material ? `Material: ${wz.material.name}.` : wz.goal === 'color' ? uiText('Color calibrado del módulo.') : uiText('Ajustes manuales.')),
        mk('li', {}, uiText`Superficie de ${Math.round(surfaceFacts().w)} × ${Math.round(surfaceFacts().h)} mm.`),
        mk('li', {}, uiText('En el editor, el control «Cámara · Resultado» mezcla la foto con la simulación.'))));
      label = uiText('Abrir el editor');
      valid = true;
    }
    body.replaceChildren(...kids);
    next.querySelector('span').textContent = label;
    next.disabled = !valid;
    back.disabled = wz.step === 0 || wz.busy;
  }

  async function finish() {
    const defaults = {};
    if (wz.material) for (const [mode, v] of Object.entries(wz.material.entries)) defaults[mode] = v;
    const doc = {v: 1, objs: [], photo: wz.data, mask: wz.mask, goal: wz.goal, tone: wz.tone, defaults: Object.keys(defaults).length ? defaults : null};
    await window.addProject?.(wz.material?.name ? `${GOALS[wz.goal].label} · ${wz.material.name}` : GOALS[wz.goal].label, doc);
  }

  next.addEventListener('click', async () => {
    if (wz.step === 4) { await finish(); return; }
    wz.step++;
    wz.error = '';
    if (wz.step === 1 && !wz.mask) { render(); await detect(); return; }
    render();
  });
  back.addEventListener('click', () => { wz.step = Math.max(0, wz.step - 1); wz.error = ''; render(); });
  $('#wz-blank').addEventListener('click', () => window.addProject?.());
  window.addEventListener('section', () => { if (window.currentPage === 'nuevo') { wz = fresh(); photo.removeAttribute('src'); render(); } });
  window.startWizard = () => { location.hash = '#nuevo'; };
  render();
}
