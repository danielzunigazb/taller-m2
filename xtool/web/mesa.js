const $ = (selector) => document.querySelector(selector);
const svgNS = 'http://www.w3.org/2000/svg';
const state = {
  photo: null, capture: null, phase: 'align', points: [], busy: false,
  columns: 4, rows: 2, cursor: [216, 169.5],
};
const overlay = $('#overlay');
const corners = [uiText('superior izquierda'), uiText('superior derecha'), uiText('inferior derecha'), uiText('inferior izquierda')];
const presets = [[24, 22], [408, 22], [408, 317], [24, 317]];
const format = new Intl.NumberFormat(uiLanguage, {maximumFractionDigits: 1});
const steppers = [...document.querySelectorAll('[data-change]')];
const lerp = (a, b, t) => a.map((value, i) => value + (b[i] - value) * t);
const distance = (a, b) => Math.hypot(a[0] - b[0], a[1] - b[1]);
const clamp = (value, limit) => Math.min(limit, Math.max(0, value));

function svg(tag, attrs, label) {
  const node = document.createElementNS(svgNS, tag);
  for (const [key, value] of Object.entries(attrs)) node.setAttribute(key, value);
  if (label) node.textContent = label;
  return node;
}

function line(group, a, b, style) {
  group.append(svg('line', {x1: a[0], y1: a[1], x2: b[0], y2: b[1], class: style}));
}

function draw() {
  const points = state.points;
  const strokes = $('#cut-lines');
  const marks = $('#corners');
  strokes.replaceChildren();
  marks.replaceChildren();
  points.forEach(([x, y], index) => {
    if (index) line(strokes, points[index - 1], points[index], 'boundary');
    marks.append(svg('circle', {cx: x, cy: y, r: 5.4, class: 'point'}));
    marks.append(svg('text', {x, y: y + 0.5, class: 'point-text'}, String(index + 1)));
  });
  if (points.length < 4) return;
  const [tl, tr, br, bl] = points;
  line(strokes, bl, tl, 'boundary');
  const segments = [];
  for (let column = 1; column < state.columns; column++) {
    const t = column / state.columns;
    segments.push([lerp(tl, tr, t), lerp(bl, br, t)]);
  }
  for (let row = 1; row < state.rows; row++) {
    const t = row / state.rows;
    segments.push([lerp(tl, bl, t), lerp(tr, br, t)]);
  }
  segments.forEach(([a, b]) => line(strokes, a, b, 'guide-shadow'));
  segments.forEach(([a, b]) => line(strokes, a, b, 'cutline'));
}

function notice(text = '', tone = '') {
  const node = $('#notice');
  node.hidden = !text;
  node.textContent = text;
  node.dataset.tone = tone;
}

function render() {
  const aligned = state.points.length === 4;
  const reviewing = state.phase !== 'align';
  const complete = state.phase === 'done';
  const placing = Boolean(state.photo && !aligned && !state.busy);
  $('#capture').disabled = state.busy;
  $('#capture span').textContent = state.photo ? uiText('Nueva foto') : uiText('Tomar foto');
  $('#photo').hidden = !state.photo;
  $('#empty').hidden = Boolean(state.photo);
  overlay.toggleAttribute('hidden', !state.photo);
  overlay.classList.toggle('active', placing);
  overlay.tabIndex = placing ? 0 : -1;
  overlay.setAttribute('aria-disabled', String(!placing));
  overlay.setAttribute('aria-label', placing ? uiText`Marcar esquina ${corners[state.points.length]}. Usa las flechas y pulsa Intro.` : uiText('Trazado de la hoja'));
  $('#cursor').toggleAttribute('hidden', !placing);
  $('#cursor').setAttribute('transform', `translate(${state.cursor.join(' ')})`);
  $('#realign').hidden = !state.points.length || reviewing;
  $('#realign').disabled = state.busy;
  $('#settings').hidden = reviewing;
  $('#review-details').hidden = !reviewing;
  $('#confirm-position').disabled = state.busy || complete;
  $('#back').disabled = state.busy;
  $('#job-title').textContent = reviewing ? uiText('Revisar trazado') : uiText('Dividir hoja');
  $('#job-description').hidden = reviewing;
  steppers.forEach((button) => {
    const next = state[button.dataset.field] + Number(button.dataset.change);
    button.disabled = state.busy || next < 1 || next > 12;
  });
  $('#columns').textContent = state.columns;
  $('#rows').textContent = state.rows;
  const count = state.columns * state.rows;
  $('#piece-count').textContent = count;
  const [tl, tr, br, bl] = state.points;
  if (aligned) {
    const w = (distance(tl, tr) + distance(bl, br)) / (2 * state.columns);
    const h = (distance(tl, bl) + distance(tr, br)) / (2 * state.rows);
    $('#piece-size').textContent = `${format.format(w)} × ${format.format(h)} mm`;
  } else $('#piece-size').textContent = uiText('Por alinear');
  $('#guide').textContent = !state.photo ? uiText('Aquí aparecerán la hoja y las líneas de corte.')
    : aligned ? uiText('Las líneas azules muestran por dónde se dividirá la hoja.')
    : uiText`Marca la esquina ${corners[state.points.length]} (${state.points.length + 1} de 4).`;
  $('#step-align').toggleAttribute('aria-current', !reviewing);
  $('#step-review').toggleAttribute('aria-current', reviewing);
  (reviewing ? $('#step-review') : $('#step-align')).setAttribute('aria-current', 'step');
  $('#review').disabled = state.busy || !aligned || count < 2 || complete
    || (reviewing && !$('#confirm-position').checked);
  $('#review span').textContent = complete ? uiText('Trazado revisado')
    : reviewing ? uiText('Confirmar trazado') : uiText('Revisar trabajo');
  $('#review use').setAttribute('href', reviewing ? '#icon-check' : '#icon-arrow');
  $('#action-help').textContent = reviewing ? uiText('La revisión no inicia ningún corte.')
    : !aligned ? uiText('Marca las cuatro esquinas para revisar.')
    : count < 2 ? uiText('Añade una fila o columna para dividir la hoja.')
    : uiText('Se tomará otra foto para comprobar la posición.');
  draw();
}

function resetAlignment() {
  state.points = [];
  state.cursor = presets[0];
  state.phase = 'align';
  $('#confirm-position').checked = false;
}

function valid(points) {
  if (points.some((p, i) => points.slice(0, i).some((q) => distance(p, q) < 5))) return false;
  if (points.length !== 4) return true;
  return points.every(([x, y], i) => {
    const [bx, by] = points[(i + 1) % 4];
    const [cx, cy] = points[(i + 2) % 4];
    return (bx - x) * (cy - by) - (by - y) * (cx - bx) > 0;
  });
}

function mark(point) {
  if (!state.photo || state.busy || state.points.length === 4) return;
  const next = [...state.points, point];
  if (!valid(next)) {
    notice(uiText('Sigue el orden indicado y marca esquinas distintas de la hoja.'), 'error');
    return;
  }
  notice();
  state.points = next;
  if (next.length < 4) state.cursor = presets[next.length];
  render();
  if (next.length === 4) $('#review').focus();
}

overlay.addEventListener('click', (event) => {
  const matrix = overlay.getScreenCTM();
  if (!matrix) return;
  const point = new DOMPoint(event.clientX, event.clientY).matrixTransform(matrix.inverse());
  mark([clamp(point.x, 432), clamp(point.y, 339)]);
});

overlay.addEventListener('keydown', (event) => {
  if (state.points.length === 4 || state.busy) return;
  if (event.key === 'Enter' || event.key === ' ') {
    event.preventDefault();
    mark(state.cursor);
    return;
  }
  const movement = {ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1]}[event.key];
  if (!movement) return;
  event.preventDefault();
  const amount = event.shiftKey ? 10 : 1;
  state.cursor = state.cursor.map((value, i) => clamp(value + amount * movement[i], i ? 339 : 432));
  $('#cursor').setAttribute('transform', `translate(${state.cursor.join(' ')})`);
});

async function photo(review) {
  if (state.busy) return;
  state.busy = true;
  notice(review ? uiText('Comprobando la hoja con una foto nueva…') : uiText('Tomando una foto de la mesa…'));
  render();
  try {
    const response = await fetch(review ? '/api/review' : '/api/capture', {
      method: 'POST', headers: {'X-Mesa': 'foto', 'X-Mesa-Captura': state.capture ?? ''},
    });
    if (!response.ok) {
      if (response.status === 409) {
        resetAlignment();
        state.capture = null;
        if (state.photo) URL.revokeObjectURL(state.photo);
        state.photo = null;
        $('#photo').removeAttribute('src');
        $('#photo-label').textContent = uiText('Cámara superior');
      }
      throw new Error(uiText(await response.text()));
    }
    const next = URL.createObjectURL(await response.blob());
    const previous = state.photo;
    $('#photo').src = next;
    state.photo = next;
    state.capture = response.headers.get('X-Mesa-Captura');
    if (previous) URL.revokeObjectURL(previous);
    $('#photo-label').textContent = review ? uiText('Foto de revisión') : uiText('Foto de la cámara superior');
    const moved = response.headers.get('X-Mesa-Material') === 'cambio';
    if (!review || moved) {
      resetAlignment();
      notice(moved ? uiText('La foto cambió. Marca de nuevo las esquinas antes de revisar.') : '', moved ? 'error' : '');
    } else {
      state.phase = 'review';
      $('#confirm-position').checked = false;
      notice();
    }
  } catch (error) {
    notice(error instanceof TypeError ? uiText('No pude conectar con Mesa. Comprueba que la aplicación siga abierta.') : error.message, 'error');
  } finally {
    state.busy = false;
    render();
    if (state.phase === 'review') $('#confirm-position').focus();
    else if (state.photo && state.points.length === 0) overlay.focus();
  }
}

$('#capture').addEventListener('click', () => photo(false));
$('#realign').addEventListener('click', () => {
  resetAlignment();
  notice();
  render();
  overlay.focus();
});
$('#back').addEventListener('click', () => {
  state.phase = 'align';
  notice();
  render();
  $('#review').focus();
});
$('#review').addEventListener('click', () => {
  if (state.phase === 'align') {
    photo(true);
  } else if (state.phase === 'review' && $('#confirm-position').checked) {
    state.phase = 'done';
    notice(uiText('Trazado revisado. No se ha enviado a la máquina.'), 'done');
    render();
    $('#back').focus();
  }
});
$('#confirm-position').addEventListener('change', render);
steppers.forEach((button) => button.addEventListener('click', () => {
  state[button.dataset.field] += Number(button.dataset.change);
  render();
}));

render();
