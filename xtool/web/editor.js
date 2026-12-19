'use strict';
{
  const NS = 'http://www.w3.org/2000/svg';
  const BED = {w: 432, h: 339};
  const svg = $('#ed-svg'), layerObjs = $('#ed-objs'), layerUi = $('#ed-ui'), gridLayer = $('#ed-gridlines');
  const clipPath = el('path', {id: 'ed-maskclip-path'});
  svg.insertBefore(el('defs', {}, el('clipPath', {id: 'ed-maskclip'}, clipPath)), svg.firstChild);
  const layerMask = el('g', {id: 'ed-mask'});
  svg.insertBefore(layerMask, layerObjs);
  const props = $('#ed-props'), layersList = $('#ed-layers'), hint = $('#ed-hint');
  const warn = document.createElement('p');
  warn.className = 'ed-hint ed-warn';
  warn.setAttribute('role', 'status');
  hint.after(warn);
  const OPS = {cut: uiText('Cortar'), engrave: uiText('Grabar'), color: 'Color'};
  const OP_COLOR = {cut: '#d4202a', engrave: '#124a83', color: '#8a3fc4'};
  const TOOLS = [
    ['select', uiText('Seleccionar'), 'V'], ['rect', uiText('Rectángulo'), 'R'], ['rrect', uiText('Rect. redondeado'), 'Q'], ['ellipse', uiText('Círculo'), 'C'], ['line', uiText('Línea'), 'L'],
    ['poly', uiText('Polígono'), 'G'], ['star', uiText('Estrella'), 'S'], ['pen', uiText('Pluma (curvas)'), 'P'], ['node', uiText('Nodos'), 'A'], ['measure', uiText('Medir'), 'M'],
    ['text', uiText('Texto'), 'T'], ['image', uiText('Imagen'), 'Ctrl+I'],
  ];
  const TOOL_KEYS = Object.fromEntries(TOOLS.filter((t) => t[2].length === 1).map((t) => [t[2].toLowerCase(), t[0]]));
  const fmt = new Intl.NumberFormat(uiLanguage, {maximumFractionDigits: 2});
  const st = {
    objs: [], sel: new Set(), tool: 'select', undo: [], redo: [], clipboard: null, drag: null, pen: null,
    view: {x: 0, y: 0, w: BED.w, h: BED.h}, lockRatio: true, canvases: null,
    crop: null, photo: null, mask: null, goal: null, tone: null, defaults: null, mix: 0, expectPhoto: false,
    guides: {x: [], y: []}, rulers: true, openBlocks: new Set(['divide']), measure: null, nodeSel: null, cursor: null, snapHit: null,
    division: {source: 'auto', cols: 2, rows: 2, margin: 0, gap: 2, extension: 0, mode: 'lines', border: false, r: 0, preview: false,
      x: 0, y: 0, w: 210, h: 297},
  };
  let saveHook = () => {};

  // ---------------------------------------------------------------- utilidades
  const fam = (o) => `'${String(o.font || 'Overpass').replace(/['"\\]/g, '')}', sans-serif`;
  const uid = () => 'o' + Math.random().toString(36).slice(2, 9);
  const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
  const round = (v) => Math.round(v * 1000) / 1000;
  function el(tag, attrs = {}, ...kids) {
    const node = document.createElementNS(NS, tag);
    for (const [k, v] of Object.entries(attrs)) { if (k === 'style') node.style.cssText = v; else node.setAttribute(k, v); }
    node.append(...kids);
    return node;
  }
  function h(tag, attrs = {}, ...kids) {
    const node = document.createElement(tag);
    for (const [k, v] of Object.entries(attrs)) {
      if (k === 'class') node.className = v;
      else if (k.startsWith('on')) node.addEventListener(k.slice(2), v);
      else if (v === true) node.setAttribute(k, '');
      else if (v !== false && v != null) node.setAttribute(k, v);
    }
    node.append(...kids);
    return node;
  }
  const byId = (id) => st.objs.find((o) => o.id === id);
  const selected = () => st.objs.filter((o) => st.sel.has(o.id));

  // ---------------------------------------------------------------- geometría
  function arc(cx, cy, r, a0, a1, n, out) {
    for (let i = 0; i <= n; i++) {
      const a = (a0 + (a1 - a0) * i / n) * Math.PI / 180;
      out.push([cx + r * Math.cos(a), cy + r * Math.sin(a)]);
    }
  }
  // Nodos de Bézier: {p:[x,y], i:[dx,dy]|null, o:[dx,dy]|null}. Los puntos y las asas se guardan normalizados al
  // tamaño del objeto (como `pts`); `sx`, `sy` son los milímetros por unidad para decidir cuántos tramos usar.
  function bezierPoints(a, b, sx, sy) {
    const p0 = a.p, p3 = b.p, p1 = [a.p[0] + (a.o?.[0] ?? 0), a.p[1] + (a.o?.[1] ?? 0)], p2 = [b.p[0] + (b.i?.[0] ?? 0), b.p[1] + (b.i?.[1] ?? 0)];
    if (!a.o && !b.i) return [p3];
    const chord = Math.hypot((p3[0] - p0[0]) * sx, (p3[1] - p0[1]) * sy) + Math.hypot((p1[0] - p0[0]) * sx, (p1[1] - p0[1]) * sy) + Math.hypot((p3[0] - p2[0]) * sx, (p3[1] - p2[1]) * sy);
    const n = clamp(Math.ceil(chord / 0.6), 6, 80), out = [];
    for (let k = 1; k <= n; k++) {
      const t = k / n, u = 1 - t;
      out.push([u * u * u * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t * t * t * p3[0], u * u * u * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t * t * t * p3[1]]);
    }
    return out;
  }
  function flattenNodes(nodes, closed, sx = 1, sy = 1) {
    if (!nodes.length) return [];
    const pts = [nodes[0].p];
    const last = closed ? nodes.length : nodes.length - 1;
    for (let i = 0; i < last; i++) pts.push(...bezierPoints(nodes[i], nodes[(i + 1) % nodes.length], sx, sy));
    if (closed) pts.pop();   // el último punto coincide con el primero
    return pts;
  }
  // Redondea las esquinas de una poligonal con arcos de radio r (mm), sin pasarse de la mitad de cada lado.
  function fillet(pts, closed, r) {
    const n = pts.length;
    if (n < 3 || !(r > 0.01)) return pts;
    const out = [];
    for (let i = 0; i < n; i++) {
      const cur = pts[i];
      if (!closed && (i === 0 || i === n - 1)) { out.push(cur); continue; }
      const prev = pts[(i - 1 + n) % n], next = pts[(i + 1) % n];
      const l1 = Math.hypot(prev[0] - cur[0], prev[1] - cur[1]), l2 = Math.hypot(next[0] - cur[0], next[1] - cur[1]);
      if (l1 < 1e-6 || l2 < 1e-6) { out.push(cur); continue; }
      const v1 = [(prev[0] - cur[0]) / l1, (prev[1] - cur[1]) / l1], v2 = [(next[0] - cur[0]) / l2, (next[1] - cur[1]) / l2];
      const ang = Math.acos(clamp(v1[0] * v2[0] + v1[1] * v2[1], -1, 1));
      if (ang < 0.05 || ang > Math.PI - 0.02) { out.push(cur); continue; }
      const t = Math.min(r / Math.tan(ang / 2), l1 / 2, l2 / 2), rr = t * Math.tan(ang / 2);
      const bis = [v1[0] + v2[0], v1[1] + v2[1]], bl = Math.hypot(bis[0], bis[1]);
      const center = [cur[0] + bis[0] / bl * rr / Math.sin(ang / 2), cur[1] + bis[1] / bl * rr / Math.sin(ang / 2)];
      const p1 = [cur[0] + v1[0] * t, cur[1] + v1[1] * t], p2 = [cur[0] + v2[0] * t, cur[1] + v2[1] * t];
      let a0 = Math.atan2(p1[1] - center[1], p1[0] - center[0]), a1 = Math.atan2(p2[1] - center[1], p2[0] - center[0]);
      let d = a1 - a0;
      while (d > Math.PI) d -= 2 * Math.PI;
      while (d < -Math.PI) d += 2 * Math.PI;
      const steps = clamp(Math.ceil(Math.abs(d) * rr / 0.4), 3, 28);
      for (let k = 0; k <= steps; k++) { const a = a0 + d * k / steps; out.push([center[0] + rr * Math.cos(a), center[1] + rr * Math.sin(a)]); }
    }
    return out;
  }
  function localSubs(o) {
    const {w, h} = o;
    if (o.type === 'rect') {
      const r = clamp(o.r || 0, 0, Math.min(w, h) / 2);
      if (r < 0.01) return [{pts: [[0, 0], [w, 0], [w, h], [0, h]], closed: true}];
      const pts = [];
      arc(w - r, r, r, -90, 0, 8, pts); arc(w - r, h - r, r, 0, 90, 8, pts);
      arc(r, h - r, r, 90, 180, 8, pts); arc(r, r, r, 180, 270, 8, pts);
      return [{pts, closed: true}];
    }
    if (o.type === 'ellipse') {
      const pts = [];
      for (let i = 0; i < 96; i++) {
        const a = i / 96 * 2 * Math.PI;
        pts.push([w / 2 + w / 2 * Math.cos(a), h / 2 + h / 2 * Math.sin(a)]);
      }
      return [{pts, closed: true}];
    }
    if (o.type === 'poly' || o.type === 'star') {
      const n = clamp(Math.round(o.sides || 5), 3, 24), pts = [];
      const total = o.type === 'star' ? 2 * n : n, inner = clamp(o.ratio ?? 0.5, 0.1, 0.95);
      for (let i = 0; i < total; i++) {
        const a = -Math.PI / 2 + i * 2 * Math.PI / total, k = o.type === 'star' && i % 2 ? inner : 1;
        pts.push([w / 2 + w / 2 * k * Math.cos(a), h / 2 + h / 2 * k * Math.sin(a)]);
      }
      return [{pts: o.cr > 0.01 ? fillet(pts, true, o.cr) : pts, closed: true}];
    }
    if (o.type === 'path' || o.type === 'line') return o.subs.map((s) => {
      if (s.nodes?.length) {
        const px = s.nodes.map((n) => ({p: [n.p[0] * w, n.p[1] * h], i: n.i && [n.i[0] * w, n.i[1] * h], o: n.o && [n.o[0] * w, n.o[1] * h]}));
        return {closed: s.closed, pts: flattenNodes(px, s.closed)};
      }
      const pts = s.pts.map(([x, y]) => [x * w, y * h]);
      return {closed: s.closed, pts: o.cr > 0.01 && pts.length <= 80 ? fillet(pts, s.closed, o.cr) : pts};
    });
    return [];
  }
  function xf(o) {
    const cx = o.w / 2, cy = o.h / 2, a = (o.rot || 0) * Math.PI / 180, c = Math.cos(a), s = Math.sin(a);
    return ([px, py]) => {
      const x = (o.fx ? o.w - px : px) - cx, y = (o.fy ? o.h - py : py) - cy;
      return [o.x + cx + x * c - y * s, o.y + cy + x * s + y * c];
    };
  }
  function bounds(o) {
    const f = xf(o), pts = [[0, 0], [o.w, 0], [o.w, o.h], [0, o.h]].map(f);
    const xs = pts.map((p) => p[0]), ys = pts.map((p) => p[1]);
    const x = Math.min(...xs), y = Math.min(...ys);
    return {x, y, w: Math.max(...xs) - x, h: Math.max(...ys) - y};
  }
  function selBounds(list) {
    const b = list.map(bounds);
    const x = Math.min(...b.map((r) => r.x)), y = Math.min(...b.map((r) => r.y));
    return {x, y, w: Math.max(...b.map((r) => r.x + r.w)) - x, h: Math.max(...b.map((r) => r.y + r.h)) - y};
  }
  function worldSubs(o) {
    const f = xf(o);
    return localSubs(o).map((s) => ({closed: s.closed, pts: s.pts.map(f)}));
  }
  const hasAdj = (o) => Boolean(o.adj && (o.adj.b || o.adj.c || o.adj.inv));
  function adjValues(o) {
    const a = o.adj ?? {}, b = (a.b || 0) / 100 * 0.5, c = a.c || 0;
    const k = c >= 0 ? 1 + c / 100 * 3 : 1 + c / 100;   // contraste: 0 (gris liso) … 4
    return a.inv ? {slope: -k, intercept: 0.5 * k + 0.5 + b} : {slope: k, intercept: 0.5 - 0.5 * k + b};
  }
  const isVector = (o) => ['rect', 'ellipse', 'line', 'poly', 'star', 'path'].includes(o.type);
  const isBitmap = (o) => o.type === 'image' || o.type === 'text';
  const defaultOp = (mode = 'cut') => st.defaults?.[mode] ? {mode, ...st.defaults[mode]} : mode === 'cut' ? {mode, power: 100, speed: 10, passes: 1} : {mode, power: 20, speed: 40, passes: 1};

  function make(type, x, y, w, h, extra = {}) {
    const n = st.objs.filter((o) => o.type === type).length + 1;
    const names = {rect: uiText('Rectángulo'), ellipse: uiText('Círculo'), line: uiText('Línea'), poly: uiText('Polígono'), star: uiText('Estrella'), path: uiText('Trazo'), text: uiText('Texto'), image: uiText('Imagen')};
    return {id: uid(), type, name: `${names[type]} ${n}`, x, y, w, h, rot: 0, fx: false, fy: false, r: 0, locked: false, hidden: false,
      group: null, op: defaultOp(isBitmap({type}) ? (st.goal === 'color' ? 'color' : 'engrave') : (st.goal === 'engrave' ? 'engrave' : 'cut')), ...extra};
  }

  // ---------------------------------------------------------------- historial y guardado
  const snapshot = () => JSON.stringify(st.objs);
  function checkpoint() {
    st.undo.push(snapshot());
    if (st.undo.length > 100) st.undo.shift();
    st.redo = [];
  }
  function restore(json) {
    st.objs = JSON.parse(json);
    st.sel = new Set([...st.sel].filter((id) => byId(id)));
    changed(false);
  }
  function undo() { if (st.undo.length) { st.redo.push(snapshot()); restore(st.undo.pop()); } }
  function redo() { if (st.redo.length) { st.undo.push(snapshot()); restore(st.redo.pop()); } }
  function mutate(fn) { checkpoint(); fn(); changed(); }
  function changed(save = true) {
    if (st.crop && (!byId(st.crop.id) || !st.sel.has(st.crop.id))) st.crop = null;
    render();
    renderProps();
    renderLayers();
    if (save) saveHook();
    $('#ed-undo').disabled = !st.undo.length;
    $('#ed-redo').disabled = !st.redo.length;
    window.dispatchEvent(new Event('editor-change'));
  }

  // ---------------------------------------------------------------- dibujo
  const unit = () => {
    const matrix = svg.getScreenCTM();
    const scale = matrix ? Math.hypot(matrix.a, matrix.b) : 0;
    return scale > 0 ? 1 / scale : 1;
  };
  function point(e) {
    const m = svg.getScreenCTM();
    if (!m) return [0, 0];
    const p = new DOMPoint(e.clientX, e.clientY).matrixTransform(m.inverse());
    return [p.x, p.y];
  }
  function pathData(subs) {
    return subs.map((s) => 'M' + s.pts.map((p) => `${round(p[0])} ${round(p[1])}`).join('L') + (s.closed ? 'Z' : '')).join('');
  }
  function transformAttr(o) {
    return `translate(${o.x} ${o.y}) translate(${o.w / 2} ${o.h / 2}) rotate(${o.rot || 0}) scale(${o.fx ? -1 : 1} ${o.fy ? -1 : 1}) translate(${-o.w / 2} ${-o.h / 2})`;
  }
  function shapeNode(o) {
    const g = el('g', {transform: transformAttr(o), 'data-id': o.id});
    if (o.hidden) g.setAttribute('display', 'none');
    if (isVector(o)) {
      const d = pathData(localSubs(o)), color = OP_COLOR[o.op.mode] ?? OP_COLOR.cut;
      g.append(el('path', {d, class: 'ed-hit', fill: 'transparent', stroke: 'transparent', 'stroke-width': 3, 'vector-effect': 'non-scaling-stroke'}));
      const burns = o.op.mode === 'engrave' && localSubs(o).some((sub) => sub.closed);
      g.append(el('path', {d, class: `ed-shape${burns ? ' ed-fill' : ''}${o.op.mode === 'cut' ? ' ed-kerf' : ''}`, style: `--c:${color}`, fill: 'none', stroke: color, 'stroke-width': 0.5, 'stroke-linejoin': 'round'}));
    } else if (o.type === 'text') {
      const t = el('text', {'font-size': o.size, 'font-family': fam(o), 'font-weight': o.bold ? 700 : 400, fill: '#111', 'letter-spacing': o.spacing || 0, 'xml:space': 'preserve'});
      o.text.split('\n').forEach((line, i) => { const span = el('tspan', {x: 0, y: o.size * 0.92 + i * o.size * 1.2}); span.textContent = line || ' '; t.append(span); });
      g.append(el('rect', {x: 0, y: 0, width: o.w, height: o.h, fill: 'transparent', class: 'ed-hit'}), t);
    } else if (o.type === 'image') {
      const filter = {};
      if (hasAdj(o)) {
        const {slope, intercept} = adjValues(o), fid = `adj-${o.id}`;
        const func = (tag) => el(tag, {type: 'linear', slope, intercept});
        g.append(el('defs', {}, el('filter', {id: fid, 'color-interpolation-filters': 'sRGB'}, el('feComponentTransfer', {}, func('feFuncR'), func('feFuncG'), func('feFuncB')))));
        filter.filter = `url(#${fid})`;
      }
      if (o.crop) {
        const c = o.crop;
        g.append(el('svg', {x: 0, y: 0, width: o.w, height: o.h, viewBox: `${c.x} ${c.y} ${c.w} ${c.h}`, preserveAspectRatio: 'none'},
          el('image', {href: o.src, x: 0, y: 0, width: 1, height: 1, preserveAspectRatio: 'none', ...filter})));
      } else g.append(el('image', {href: o.src, x: 0, y: 0, width: o.w, height: o.h, preserveAspectRatio: 'none', ...filter}));
      g.append(el('rect', {x: 0, y: 0, width: o.w, height: o.h, fill: 'transparent', class: 'ed-hit'}));
      if (o.clipMask && st.mask) return el('g', {'clip-path': 'url(#ed-maskclip)'}, g);
    }
    return g;
  }
  function inPolygon(p, poly) {
    let inside = false;
    for (let i = 0, j = poly.length - 1; i < poly.length; j = i++) {
      const [xi, yi] = poly[i], [xj, yj] = poly[j];
      if ((yi > p[1]) !== (yj > p[1]) && p[0] < (xj - xi) * (p[1] - yi) / (yj - yi) + xi) inside = !inside;
    }
    return inside;
  }
  function insideMask(p) {
    const mask = st.mask;
    return inPolygon(p, mask) || mask.some((a, i) => {
      const b = mask[(i + 1) % mask.length], dx = b[0] - a[0], dy = b[1] - a[1];
      const lengthSq = dx * dx + dy * dy;
      const t = lengthSq ? clamp(((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / lengthSq, 0, 1) : 0;
      return Math.hypot(p[0] - a[0] - t * dx, p[1] - a[1] - t * dy) < 0.01;
    });
  }
  function outsideMask(o) {
    if (!st.mask || o.hidden || (o.type === 'image' && o.clipMask)) return false;
    const pts = isVector(o) ? worldSubs(o).flatMap((s) => s.pts)
      : [[0, 0], [o.w, 0], [o.w, o.h], [0, o.h]].map(xf(o));
    return pts.some((p) => !insideMask(p));
  }
  function renderMask() {
    layerMask.replaceChildren();
    clipPath.setAttribute('d', st.mask ? 'M' + st.mask.map((p) => `${round(p[0])} ${round(p[1])}`).join('L') + 'Z' : '');
    svg.style.setProperty('--mix', String(st.mix));
    svg.style.setProperty('--tone', st.tone || '#d8c7a8');
    svg.style.setProperty('--burn', `color-mix(in srgb, ${st.tone || '#d8c7a8'} 40%, #000)`);
    if (st.mask) {
      const poly = 'M' + st.mask.map((p) => `${round(p[0])} ${round(p[1])}`).join('L') + 'Z';
      layerMask.append(
        el('path', {d: poly, fill: st.tone || '#d8c7a8', 'fill-opacity': st.mix}),
        el('path', {d: `M0 0H${BED.w}V${BED.h}H0Z${poly}`, 'fill-rule': 'evenodd', fill: '#0b1520', 'fill-opacity': 0.42}),
        el('path', {d: poly, fill: 'none', class: 'ed-maskline', 'stroke-width': 1.2 * unit(), 'stroke-dasharray': `${5 * unit()} ${3 * unit()}`}));
    }
    $('#ed-bg').setAttribute('opacity', String(1 - st.mix));
    const out = st.objs.filter(outsideMask).length;
    warn.textContent = out ? uiText`${out} ${out === 1 ? uiText('objeto sale') : uiText('objetos salen')} de la máscara. Revisa su posición sobre la foto.` : '';
  }
  function toLocal(o, p) {
    const a = -(o.rot || 0) * Math.PI / 180, c = Math.cos(a), s = Math.sin(a);
    const dx = p[0] - (o.x + o.w / 2), dy = p[1] - (o.y + o.h / 2);
    let x = dx * c - dy * s + o.w / 2, y = dx * s + dy * c + o.h / 2;
    if (o.fx) x = o.w - x;
    if (o.fy) y = o.h - y;
    return [x, y];
  }
  function startCrop(o) {
    const c = o.crop ?? {x: 0, y: 0, w: 1, h: 1}, W = o.w / c.w, H = o.h / c.h;
    st.crop = {id: o.id, rect: {x: 0, y: 0, w: o.w, h: o.h}, full: {x: -c.x * W, y: -c.y * H, w: W, h: H}};
    hint.textContent = uiText('Arrastra los bordes o las esquinas hasta dejar solo lo que quieres. Arrastra dentro para mover el recorte. Intro aplica, Esc cancela.');
    changed(false);
  }
  function cancelCrop() { if (st.crop) { st.crop = null; hint.textContent = ''; changed(false); } }
  function applyCrop() {
    const k = st.crop, o = k && byId(k.id);
    if (!o) { cancelCrop(); return; }
    const r = k.rect, f = k.full, center = xf(o)([r.x + r.w / 2, r.y + r.h / 2]);
    const crop = {x: (r.x - f.x) / f.w, y: (r.y - f.y) / f.h, w: r.w / f.w, h: r.h / f.h};
    st.crop = null;
    hint.textContent = '';
    mutate(() => {
      o.crop = crop;
      o.w = r.w; o.h = r.h;
      o.x = center[0] - r.w / 2; o.y = center[1] - r.h / 2;
    });
  }
  const clearCrop = (o) => {
    if (!o.crop) return;
    const c = o.crop, W = o.w / c.w, H = o.h / c.h, center = xf(o)([o.w / 2, o.h / 2]);
    mutate(() => { delete o.crop; o.w = W; o.h = H; o.x = center[0] - W / 2; o.y = center[1] - H / 2; });
  };
  function render() {
    const v = st.view;
    svg.setAttribute('viewBox', `${v.x} ${v.y} ${v.w} ${v.h}`);
    layerObjs.replaceChildren(...st.objs.map(shapeNode));
    renderMask();
    renderUi();
    renderGrid();
    svg.classList.toggle('drawing', st.tool !== 'select');
  }
  function renderGrid() {
    gridLayer.replaceChildren();
    if (!$('#ed-grid').checked) return;
    const lines = [];
    for (let x = 0; x <= BED.w; x += 10) lines.push(`M${x} 0V${BED.h}`);
    for (let y = 0; y <= BED.h; y += 10) lines.push(`M0 ${y}H${BED.w}`);
    gridLayer.append(el('path', {d: lines.join(''), class: 'ed-grid', fill: 'none', 'stroke-width': 0.15}));
  }
  function renderUi() {
    layerUi.replaceChildren();
    const u = unit(), list = selected();
    const cropping = st.crop && byId(st.crop.id);
    if (cropping) {
      const o = cropping, {rect: r, full: f} = st.crop, hs = 6 * u;
      const group = el('g', {transform: transformAttr(o)});
      group.append(
        el('image', {href: o.src, x: f.x, y: f.y, width: f.w, height: f.h, preserveAspectRatio: 'none', opacity: 0.5, 'pointer-events': 'none'}),
        el('path', {d: `M${f.x} ${f.y}h${f.w}v${f.h}h${-f.w}ZM${r.x} ${r.y}h${r.w}v${r.h}h${-r.w}Z`, 'fill-rule': 'evenodd', fill: '#0b1520', 'fill-opacity': 0.55, 'pointer-events': 'none'}),
        el('rect', {x: r.x, y: r.y, width: r.w, height: r.h, class: 'ed-sel', fill: 'transparent', 'stroke-width': 1.4 * u, 'stroke-dasharray': `${4 * u} ${3 * u}`, 'data-chandle': 'move', style: 'cursor:move'}));
      for (const [name, hx, hy] of [['nw', r.x, r.y], ['n', r.x + r.w / 2, r.y], ['ne', r.x + r.w, r.y], ['e', r.x + r.w, r.y + r.h / 2],
        ['se', r.x + r.w, r.y + r.h], ['s', r.x + r.w / 2, r.y + r.h], ['sw', r.x, r.y + r.h], ['w', r.x, r.y + r.h / 2]])
        group.append(el('rect', {x: hx - hs / 2, y: hy - hs / 2, width: hs, height: hs, class: 'ed-handle', 'data-chandle': name, 'stroke-width': 1.2 * u}));
      layerUi.append(group);
      return;
    }
    if (st.division.preview && st.openBlocks.has('divide')) renderDivisionPreview(u);
    for (const o of list) {
      layerUi.append(el('g', {transform: transformAttr(o)}, el('rect', {x: 0, y: 0, width: o.w, height: o.h, class: 'ed-sel', 'stroke-width': 1.4 * u, 'stroke-dasharray': `${4 * u} ${3 * u}`, fill: 'none'})));
    }
    if (st.tool === 'select' && list.length === 1 && !list[0].locked && !list[0].rot && !list[0].fx && !list[0].fy && list[0].type !== 'text') {
      const o = list[0], r = 5 * u;
      for (const [hx, hy, name] of [[o.x, o.y, 'nw'], [o.x + o.w, o.y, 'ne'], [o.x + o.w, o.y + o.h, 'se'], [o.x, o.y + o.h, 'sw']])
        layerUi.append(el('rect', {x: hx - r / 2, y: hy - r / 2, width: r, height: r, class: 'ed-handle', 'data-handle': name, 'stroke-width': 1.2 * u}));
    }
    if (list.length > 1) {
      const b = selBounds(list);
      layerUi.append(el('rect', {x: b.x, y: b.y, width: b.w, height: b.h, class: 'ed-sel', fill: 'none', 'stroke-width': 1 * u, 'stroke-dasharray': `${2 * u} ${2 * u}`}));
    }
    if (st.pen) {
      const nodes = st.pen.nodes, ghost = st.pen.cursor ? [...nodes, {p: st.pen.cursor, i: null, o: null}] : nodes;
      layerUi.append(el('path', {d: pathData([{pts: flattenNodes(ghost, false), closed: false}]), fill: 'none', class: 'ed-pen', 'stroke-width': 1.2 * u, 'pointer-events': 'none'}));
      for (const n of nodes) {
        if (n.o) layerUi.append(el('path', {d: `M${n.p[0] + (n.i?.[0] ?? 0)} ${n.p[1] + (n.i?.[1] ?? 0)}L${n.p[0] + n.o[0]} ${n.p[1] + n.o[1]}`, stroke: '#f4a800', 'stroke-width': 1 * u, 'pointer-events': 'none'}),
          el('circle', {cx: n.p[0] + n.o[0], cy: n.p[1] + n.o[1], r: 2.5 * u, fill: '#f4a800', 'pointer-events': 'none'}));
        layerUi.append(el('circle', {cx: n.p[0], cy: n.p[1], r: 2.8 * u, class: 'ed-handle', 'pointer-events': 'none'}));
      }
    }
    if (st.drag?.guides) for (const [x1, y1, x2, y2] of st.drag.guides) layerUi.append(el('line', {x1, y1, x2, y2, class: 'ed-guide', 'stroke-width': 1 * u}));
    if (st.drag?.box) {
      const b = st.drag.box;
      layerUi.append(el('rect', {x: Math.min(b[0], b[2]), y: Math.min(b[1], b[3]), width: Math.abs(b[2] - b[0]), height: Math.abs(b[3] - b[1]), class: 'ed-marquee', 'stroke-width': 1 * u}));
    }
    if (st.snapHit) {
      const v = st.view, {x, y} = st.snapHit;
      if (x !== null) layerUi.append(el('line', {x1: x, y1: v.y, x2: x, y2: v.y + v.h, class: 'ed-guide', 'stroke-width': 1 * u, 'pointer-events': 'none'}));
      if (y !== null) layerUi.append(el('line', {x1: v.x, y1: y, x2: v.x + v.w, y2: y, class: 'ed-guide', 'stroke-width': 1 * u, 'pointer-events': 'none'}));
    }
    renderMeasure(u);
    renderNodes(u);
    renderRulers(u);
  }

  // ---------------------------------------------------------------- guías, imán, reglas y medidas
  const RULER_SIZE = 24;
  const niceStep = (u) => [1, 2, 5, 10, 20, 50, 100, 200].find((n) => n / u >= 55) ?? 200;
  const fmt1 = (v) => fmt.format(Math.round(v * 100) / 100);
  function snapTargets() {
    const xs = [0, BED.w / 2, BED.w, ...st.guides.x], ys = [0, BED.h / 2, BED.h, ...st.guides.y];
    if (st.mask) {
      const mx = st.mask.map((q) => q[0]), my = st.mask.map((q) => q[1]);
      xs.push(Math.min(...mx), Math.max(...mx)); ys.push(Math.min(...my), Math.max(...my));
    }
    for (const o of st.objs) {
      if (o.hidden || st.sel.has(o.id)) continue;
      const r = bounds(o);
      xs.push(r.x, r.x + r.w / 2, r.x + r.w); ys.push(r.y, r.y + r.h / 2, r.y + r.h);
    }
    return {xs, ys};
  }
  // Imán de puntos: guías, bordes de la mesa, de la superficie y de los objetos. Alt lo desactiva un momento.
  function snapPoint(p, e) {
    st.snapHit = null;
    if (!$('#ed-snap').checked || e?.altKey) return p;
    const tol = 6 * unit(), {xs, ys} = snapTargets();
    const near = (list, v) => list.reduce((best, t) => (Math.abs(t - v) < tol && (best === null || Math.abs(t - v) < Math.abs(best - v)) ? t : best), null);
    const hx = near(xs, p[0]), hy = near(ys, p[1]);
    if (hx !== null || hy !== null) st.snapHit = {x: hx, y: hy};
    return [hx ?? p[0], hy ?? p[1]];
  }
  // Con Mayús el segmento salta de 15° en 15°.
  function angleSnap(a, b) {
    const dx = b[0] - a[0], dy = b[1] - a[1], len = Math.hypot(dx, dy), ang = Math.round(Math.atan2(dy, dx) / (Math.PI / 12)) * (Math.PI / 12);
    return [a[0] + len * Math.cos(ang), a[1] + len * Math.sin(ang)];
  }
  const angleOf = (a, b) => { const d = Math.atan2(b[1] - a[1], b[0] - a[0]) * 180 / Math.PI; return Math.round(d * 100) / 100 + 0; };
  function hud(x, y, text, u) {
    const t = el('text', {x, y, 'font-size': 11 * u, fill: '#fff', stroke: '#0b1520', 'stroke-width': 3 * u, 'paint-order': 'stroke', 'text-anchor': 'middle', 'pointer-events': 'none', 'font-family': 'Overpass, sans-serif'});
    t.textContent = text;
    return t;
  }
  function renderRulers(u) {
    const v = st.view, T = RULER_SIZE * u, step = niceStep(u), minor = step / 5;
    for (const axis of ['x', 'y']) for (const [i, value] of st.guides[axis].entries()) {
      const a = axis === 'x' ? [value, v.y, value, v.y + v.h] : [v.x, value, v.x + v.w, value];
      layerUi.append(el('line', {x1: a[0], y1: a[1], x2: a[2], y2: a[3], class: 'ed-ruler-guide', stroke: '#18c5d8', 'stroke-width': 1 * u, 'stroke-dasharray': `${6 * u} ${3 * u}`, 'pointer-events': 'none'}),
        el('line', {x1: a[0], y1: a[1], x2: a[2], y2: a[3], stroke: 'transparent', 'stroke-width': 9 * u, 'data-guide': `${axis}:${i}`, style: `cursor:${axis === 'x' ? 'ew-resize' : 'ns-resize'}`}));
    }
    if (!st.rulers) return;
    layerUi.append(
      el('rect', {x: v.x, y: v.y, width: v.w, height: T, fill: '#0b1520', 'fill-opacity': 0.9, 'data-ruler': 'y', style: 'cursor:ns-resize'}),
      el('rect', {x: v.x, y: v.y, width: T, height: v.h, fill: '#0b1520', 'fill-opacity': 0.9, 'data-ruler': 'x', style: 'cursor:ew-resize'}));
    const ticks = [], labels = [];
    for (let x = Math.ceil((v.x + T) / minor) * minor; x <= v.x + v.w; x += minor) {
      const major = Math.abs(x / step - Math.round(x / step)) < 1e-6;
      ticks.push(`M${round(x)} ${v.y + T}V${v.y + T - (major ? 10 : 5) * u}`);
      if (major) { const t = el('text', {x: x + 2 * u, y: v.y + 12 * u, 'font-size': 11 * u, fill: '#d4e0ec', 'pointer-events': 'none', 'font-family': 'Overpass, sans-serif'}); t.textContent = String(Math.round(x * 100) / 100); labels.push(t); }
    }
    for (let y = Math.ceil((v.y + T) / minor) * minor; y <= v.y + v.h; y += minor) {
      const major = Math.abs(y / step - Math.round(y / step)) < 1e-6;
      ticks.push(`M${v.x + T} ${round(y)}H${v.x + T - (major ? 10 : 5) * u}`);
      if (major) { const t = el('text', {x: v.x + 2 * u, y: y - 2 * u, 'font-size': 11 * u, fill: '#d4e0ec', 'pointer-events': 'none', 'font-family': 'Overpass, sans-serif'}); t.textContent = String(Math.round(y * 100) / 100); labels.push(t); }
    }
    layerUi.append(el('path', {d: ticks.join(''), stroke: '#9fb3c8', 'stroke-width': 0.8 * u, fill: 'none', 'pointer-events': 'none'}), ...labels,
      el('rect', {x: v.x, y: v.y, width: T, height: T, fill: '#16314d', 'pointer-events': 'none'}));
    if (st.cursor) {
      const [cx, cy] = st.cursor;
      layerUi.append(el('path', {d: `M${cx} ${v.y}v${T}M${v.x} ${cy}h${T}`, stroke: '#f4a800', 'stroke-width': 1.4 * u, 'pointer-events': 'none'}));
    }
  }
  function renderMeasure(u) {
    const m = st.measure;
    if (!m) return;
    const [a, b] = m, len = Math.hypot(b[0] - a[0], b[1] - a[1]);
    layerUi.append(el('line', {x1: a[0], y1: a[1], x2: b[0], y2: b[1], stroke: '#f4a800', 'stroke-width': 1.4 * u, 'pointer-events': 'none'}),
      el('path', {d: `M${a[0]} ${a[1]}H${b[0]}V${b[1]}`, stroke: '#f4a800', 'stroke-width': 0.8 * u, 'stroke-dasharray': `${3 * u} ${3 * u}`, fill: 'none', 'pointer-events': 'none'}),
      el('circle', {cx: a[0], cy: a[1], r: 3 * u, fill: '#f4a800', 'pointer-events': 'none'}), el('circle', {cx: b[0], cy: b[1], r: 3 * u, fill: '#f4a800', 'pointer-events': 'none'}),
      hud((a[0] + b[0]) / 2, (a[1] + b[1]) / 2 - 8 * u, uiText`${fmt1(len)} mm · ${fmt1(angleOf(a, b))}°`, u),
      hud((a[0] + b[0]) / 2, (a[1] + b[1]) / 2 + 8 * u, `Δx ${fmt1(b[0] - a[0])}  Δy ${fmt1(b[1] - a[1])}`, u));
  }

  // ---------------------------------------------------------------- nodos de Bézier
  const KAPPA = 0.5522847498;
  const lerp = (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t];
  const nodeTool = () => (st.tool === 'node' ? selected().filter((o) => ['path', 'line'].includes(o.type) && o.subs.every((s) => s.nodes))[0] ?? null : null);
  // Convierte cualquier trazo o forma en una lista de nodos (en mm, en el sistema de la mesa).
  function nodesFromShape(o) {
    const {w, h} = o, f = xf(o), lin = (d) => { const a = f([0, 0]), b = f(d); return [b[0] - a[0], b[1] - a[1]]; };
    const mk = (px, i, out, s = false) => ({p: f(px), i: i && lin(i), o: out && lin(out), s});
    const closedSubs = (list) => list.map((nodes) => ({closed: true, nodes}));
    if (o.type === 'ellipse') {
      const kx = KAPPA * w / 2, ky = KAPPA * h / 2;
      return closedSubs([[mk([w / 2, 0], [-kx, 0], [kx, 0], true), mk([w, h / 2], [0, -ky], [0, ky], true), mk([w / 2, h], [kx, 0], [-kx, 0], true), mk([0, h / 2], [0, ky], [0, -ky], true)]]);
    }
    if (o.type === 'rect') {
      const r = clamp(o.r || 0, 0, Math.min(w, h) / 2), k = KAPPA * r;
      if (r < 0.01) return closedSubs([[mk([0, 0]), mk([w, 0]), mk([w, h]), mk([0, h])]]);
      return closedSubs([[mk([r, 0], [-k, 0], null), mk([w - r, 0], null, [k, 0]), mk([w, r], [0, -k], null), mk([w, h - r], null, [0, k]),
        mk([w - r, h], [k, 0], null), mk([r, h], null, [-k, 0]), mk([0, h - r], [0, k], null), mk([0, r], null, [0, -k])]]);
    }
    if (o.type === 'poly' || o.type === 'star') {
      const pts = localSubs(o)[0].pts;
      return pts.length > 250 ? null : closedSubs([pts.map((q) => mk(q))]);
    }
    const out = [];
    for (const src of o.subs) {
      if (src.nodes) {
        out.push({closed: src.closed, nodes: src.nodes.map((n) => mk([n.p[0] * w, n.p[1] * h], n.i && [n.i[0] * w, n.i[1] * h], n.o && [n.o[0] * w, n.o[1] * h], n.s))});
      } else {
        let pts = src.pts.map(([x, y]) => [x * w, y * h]);
        if (o.cr > 0.01 && pts.length <= 80) pts = fillet(pts, src.closed, o.cr);
        if (pts.length > 250) return null;
        out.push({closed: src.closed, nodes: pts.map((q) => mk(q))});
      }
    }
    return out;
  }
  // Fija los nodos (mm) en el objeto: recalcula la caja y normaliza puntos y asas.
  function commitNodes(o, wsubs) {
    const pts = wsubs.flatMap((s) => flattenNodes(s.nodes, s.closed));
    const x0 = Math.min(...pts.map((q) => q[0])), y0 = Math.min(...pts.map((q) => q[1]));
    const w = Math.max(Math.max(...pts.map((q) => q[0])) - x0, 0.001), hh = Math.max(Math.max(...pts.map((q) => q[1])) - y0, 0.001);
    o.x = x0; o.y = y0; o.w = w; o.h = hh; o.rot = 0; o.fx = false; o.fy = false;
    for (const key of ['r', 'cr', 'sides', 'ratio']) delete o[key];
    if (o.type !== 'line') o.type = 'path';
    o.subs = wsubs.map((s) => ({closed: s.closed, nodes: s.nodes.map((n) => {
      const out = {p: [(n.p[0] - x0) / w, (n.p[1] - y0) / hh]};
      out.i = n.i ? [round(n.i[0] / w), round(n.i[1] / hh)] : null;
      out.o = n.o ? [round(n.o[0] / w), round(n.o[1] / hh)] : null;
      if (n.s) out.s = true;
      return out;
    })}));
  }
  function worldNodes(o) {   // solo vale con rot = 0 y sin reflejos: tras commitNodes siempre es así
    return o.subs.map((s) => ({closed: s.closed, nodes: s.nodes.map((n) => ({p: [o.x + n.p[0] * o.w, o.y + n.p[1] * o.h], i: n.i && [n.i[0] * o.w, n.i[1] * o.h], o: n.o && [n.o[0] * o.w, n.o[1] * o.h], s: n.s}))}));
  }
  function enterNodeEdit(o) {
    if (!o || !isVector(o) || o.locked) return false;
    if (!(o.type === 'path' || o.type === 'line') || !o.subs.every((s) => s.nodes) || o.rot || o.fx || o.fy) {
      const subs = nodesFromShape(o);
      if (!subs) { alert(uiText('Este trazo tiene demasiados puntos para editarlo nodo a nodo (máximo 250).')); return false; }
      mutate(() => commitNodes(o, subs));
    }
    st.nodeSel = null;
    return true;
  }
  function nodeNeighbors(sub, i) {
    const n = sub.nodes.length, wrap = sub.closed;
    return [sub.nodes[wrap ? (i - 1 + n) % n : i - 1] ?? null, sub.nodes[wrap ? (i + 1) % n : i + 1] ?? null];
  }
  function smoothNode(sub, i) {
    const nd = sub.nodes[i], [prev, next] = nodeNeighbors(sub, i);
    const a = prev ? prev.p : nd.p, b = next ? next.p : nd.p;
    const t = [(b[0] - a[0]) / 6, (b[1] - a[1]) / 6];
    if (!prev || !next) { const only = prev ?? next; const dir = [(only.p[0] - nd.p[0]) / 3, (only.p[1] - nd.p[1]) / 3]; nd.o = prev ? [-dir[0], -dir[1]] : dir; nd.i = prev ? dir : [-dir[0], -dir[1]]; }
    else { nd.o = t; nd.i = [-t[0], -t[1]]; }
    nd.s = true;
  }
  function nearestOnPath(o, p) {   // {s, seg, t, d, pt}
    let best = null;
    for (const [si, sub] of worldNodes(o).entries()) {
      const count = sub.closed ? sub.nodes.length : sub.nodes.length - 1;
      for (let seg = 0; seg < count; seg++) {
        const a = sub.nodes[seg], b = sub.nodes[(seg + 1) % sub.nodes.length], steps = 40;
        let prevPt = a.p;
        for (let k = 1; k <= steps; k++) {
          const t = k / steps, u = 1 - t;
          const p1 = [a.p[0] + (a.o?.[0] ?? 0), a.p[1] + (a.o?.[1] ?? 0)], p2 = [b.p[0] + (b.i?.[0] ?? 0), b.p[1] + (b.i?.[1] ?? 0)];
          const q = [u * u * u * a.p[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t * t * t * b.p[0], u * u * u * a.p[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t * t * t * b.p[1]];
          // distancia al segmento prevPt→q para una proyección fiable
          const dx = q[0] - prevPt[0], dy = q[1] - prevPt[1], len2 = dx * dx + dy * dy || 1e-9;
          const f = clamp(((p[0] - prevPt[0]) * dx + (p[1] - prevPt[1]) * dy) / len2, 0, 1), pr = [prevPt[0] + dx * f, prevPt[1] + dy * f];
          const d = Math.hypot(p[0] - pr[0], p[1] - pr[1]);
          if (!best || d < best.d) best = {s: si, seg, t: (k - 1 + f) / steps, d, pt: pr};
          prevPt = q;
        }
      }
    }
    return best;
  }
  function insertNode(o, hit) {
    const wsubs = worldNodes(o), sub = wsubs[hit.s], a = sub.nodes[hit.seg], bi = (hit.seg + 1) % sub.nodes.length, b = sub.nodes[bi], t = hit.t;
    const fresh = {p: hit.pt, i: null, o: null, s: false};
    if (a.o || b.i) {
      const p0 = a.p, p1 = [a.p[0] + (a.o?.[0] ?? 0), a.p[1] + (a.o?.[1] ?? 0)], p2 = [b.p[0] + (b.i?.[0] ?? 0), b.p[1] + (b.i?.[1] ?? 0)], p3 = b.p;
      const q01 = lerp(p0, p1, t), q12 = lerp(p1, p2, t), q23 = lerp(p2, p3, t), r0 = lerp(q01, q12, t), r1 = lerp(q12, q23, t), m = lerp(r0, r1, t);
      a.o = [q01[0] - p0[0], q01[1] - p0[1]];
      b.i = [q23[0] - p3[0], q23[1] - p3[1]];
      fresh.p = m; fresh.i = [r0[0] - m[0], r0[1] - m[1]]; fresh.o = [r1[0] - m[0], r1[1] - m[1]]; fresh.s = true;
    }
    sub.nodes.splice(hit.seg + 1, 0, fresh);
    commitNodes(o, wsubs);
    st.nodeSel = {s: hit.s, i: hit.seg + 1};
  }
  function deleteNode() {
    const o = nodeTool(), sel = st.nodeSel;
    if (!o || !sel) return;
    const wsubs = worldNodes(o), sub = wsubs[sel.s];
    if (!sub || sub.nodes.length <= (sub.closed ? 3 : 2)) { alert(uiText('Un trazo necesita al menos 2 nodos (3 si está cerrado).')); return; }
    mutate(() => { sub.nodes.splice(sel.i, 1); commitNodes(o, wsubs); });
    st.nodeSel = null;
    changed(false);
  }
  function toggleSmooth(si, i) {
    const o = nodeTool();
    if (!o) return;
    const wsubs = worldNodes(o), nd = wsubs[si].nodes[i];
    mutate(() => { if (nd.s || nd.i || nd.o) { nd.i = nd.o = null; nd.s = false; } else smoothNode(wsubs[si], i); commitNodes(o, wsubs); });
  }
  function nodeSetAll(smooth) {
    const o = nodeTool();
    if (!o) return;
    const wsubs = worldNodes(o);
    mutate(() => { for (const sub of wsubs) for (let i = 0; i < sub.nodes.length; i++) { if (smooth) smoothNode(sub, i); else { sub.nodes[i].i = sub.nodes[i].o = null; sub.nodes[i].s = false; } } commitNodes(o, wsubs); });
  }
  function toggleClosed() {
    const o = nodeTool();
    if (!o) return;
    const wsubs = worldNodes(o);
    mutate(() => { for (const sub of wsubs) sub.closed = !sub.closed; commitNodes(o, wsubs); });
  }
  function renderNodes(u) {
    const o = nodeTool();
    if (!o) return;
    const wsubs = worldNodes(o);
    for (const [si, sub] of wsubs.entries()) {
      const sel = st.nodeSel?.s === si ? st.nodeSel.i : -1;
      if (sel >= 0 && sub.nodes[sel]) {
        const n = sub.nodes[sel];
        for (const [key, name] of [['i', 'i'], ['o', 'o']]) if (n[key]) {
          const hp = [n.p[0] + n[key][0], n.p[1] + n[key][1]];
          layerUi.append(el('line', {x1: n.p[0], y1: n.p[1], x2: hp[0], y2: hp[1], stroke: '#f4a800', 'stroke-width': 1 * u, 'pointer-events': 'none'}),
            el('circle', {cx: hp[0], cy: hp[1], r: 4 * u, fill: '#f4a800', stroke: '#fff', 'stroke-width': 1 * u, 'data-hnd': `${si}:${sel}:${name}`, style: 'cursor:pointer'}));
        }
      }
      sub.nodes.forEach((n, i) => {
        const r = 4.5 * u, picked = i === sel;
        const node = n.s || n.i || n.o ? el('circle', {cx: n.p[0], cy: n.p[1], r: r * 0.95, class: 'ed-handle', 'data-node': `${si}:${i}`, 'stroke-width': 1.3 * u, style: 'cursor:move'})
          : el('rect', {x: n.p[0] - r, y: n.p[1] - r, width: 2 * r, height: 2 * r, class: 'ed-handle', 'data-node': `${si}:${i}`, 'stroke-width': 1.3 * u, style: 'cursor:move'});
        if (picked) node.setAttribute('fill', '#f4a800');
        layerUi.append(node);
      });
    }
  }

  // ---------------------------------------------------------------- interacción
  function setTool(tool) {
    if (tool === 'image') { $('#ed-import').click(); return; }
    if (st.pen && tool !== 'pen') finishPen(false);
    st.tool = tool;
    st.snapHit = null;
    if (tool !== 'measure') st.measure = null;
    if (tool === 'node') {
      const one = selected()[0];
      if (selected().length !== 1 || !one || !enterNodeEdit(one)) { st.tool = tool = 'select'; hint.textContent = uiText('Selecciona primero una forma o un trazo para editar sus nodos.'); renderToolbox(); changed(false); return; }
    } else if (tool !== 'select') st.sel = new Set();
    st.nodeSel = null;
    hint.textContent = {
      select: uiText('Haz clic en un objeto. Mayús suma a la selección. Flechas lo mueven.'),
      rect: uiText('Arrastra para dibujar. Mayús para un cuadrado.'), rrect: uiText('Arrastra para dibujar. El radio de las esquinas se ajusta en Propiedades.'), ellipse: uiText('Arrastra para dibujar. Mayús para un círculo perfecto.'),
      line: uiText('Arrastra para trazar. Mayús fuerza ángulos de 15°. Alt desactiva el imán.'), poly: uiText('Arrastra para dibujar el polígono.'), star: uiText('Arrastra para dibujar la estrella.'),
      pen: uiText('Clic para puntos rectos; clic y arrastre para curvas. Doble clic o Intro termina; clic en el primer punto cierra. Esc cancela.'),
      node: uiText('Arrastra nodos y asas. Clic sobre el trazo añade un nodo. Doble clic en un nodo alterna esquina/curva. Supr borra el nodo. Esc sale.'),
      measure: uiText('Arrastra para medir distancia y ángulo. La medida se queda hasta que cambies de herramienta. Mayús fuerza 15°.'), text: uiText('Haz clic en el lienzo donde quieras el texto.'),
    }[tool] ?? '';
    renderToolbox();
    changed(false);
  }
  function renderToolbox() {
    $('#ed-toolbox').replaceChildren(h('button', {type: 'button', class: 'ed-tool ed-tool-lib', title: uiText('Biblioteca de formas'), onclick: () => window.openShapes?.()}, h('span', {}, uiText('Formas…')), h('kbd', {}, '▦')), ...TOOLS.map(([id, label, key]) => h('button', {
      type: 'button', class: 'ed-tool', 'aria-pressed': String(st.tool === id), title: `${label} (${key})`, onclick: () => setTool(id),
    }, h('span', {}, label), h('kbd', {}, key))));
  }

  function hitTarget(e) {
    const handle = e.target.closest?.('[data-handle]');
    if (handle) return {handle: handle.dataset.handle};
    const g = e.target.closest?.('[data-id]');
    return g ? {obj: byId(g.dataset.id)} : {};
  }
  function expandGroups(ids) {
    const out = new Set(ids);
    for (const id of ids) {
      const g = byId(id)?.group;
      if (g) for (const o of st.objs) if (o.group === g) out.add(o.id);
    }
    return out;
  }
  function snapMove(list, dx, dy) {
    if (!$('#ed-snap').checked) return {dx, dy, guides: []};
    const b = selBounds(list), tol = 5 * unit();
    const others = st.objs.filter((o) => !st.sel.has(o.id) && !o.hidden).map(bounds);
    const xs = [0, BED.w / 2, BED.w, ...st.guides.x], ys = [0, BED.h / 2, BED.h, ...st.guides.y];
    for (const r of others) { xs.push(r.x, r.x + r.w / 2, r.x + r.w); ys.push(r.y, r.y + r.h / 2, r.y + r.h); }
    const best = (cands, targets) => {
      let pick = null;
      for (const c of cands) for (const t of targets) if (Math.abs(t - c) < tol && (!pick || Math.abs(t - c) < Math.abs(pick))) pick = t - c;
      return pick;
    };
    const mx = best([b.x + dx, b.x + dx + b.w / 2, b.x + dx + b.w], xs), my = best([b.y + dy, b.y + dy + b.h / 2, b.y + dy + b.h], ys);
    const guides = [];
    if (mx != null) { dx += mx; guides.push([b.x + dx, 0, b.x + dx, BED.h], [b.x + dx + b.w, 0, b.x + dx + b.w, BED.h], [b.x + dx + b.w / 2, 0, b.x + dx + b.w / 2, BED.h]); }
    if (my != null) { dy += my; guides.push([0, b.y + dy, BED.w, b.y + dy], [0, b.y + dy + b.h, BED.w, b.y + dy + b.h], [0, b.y + dy + b.h / 2, BED.w, b.y + dy + b.h / 2]); }
    return {dx, dy, guides: mx != null || my != null ? guides.filter(([a, , c]) => a === c ? mx != null : my != null) : []};
  }

  svg.addEventListener('pointerdown', (e) => {
    if (e.button === 1 || (e.button === 0 && e.shiftKey && e.altKey) || st.spaceDown) {
      st.drag = {kind: 'pan', start: [e.clientX, e.clientY], view: {...st.view}};
      svg.setPointerCapture(e.pointerId);
      return;
    }
    if (e.button !== 0) return;
    svg.focus();
    const p = point(e);
    if (!st.crop) {
      const ruler = e.target.closest?.('[data-ruler]'), guide = e.target.closest?.('[data-guide]');
      if (ruler && !st.pen) {   // arrastrar desde la regla crea una guía
        const axis = ruler.dataset.ruler;
        st.guides[axis].push(p[axis === 'x' ? 0 : 1]);
        st.drag = {kind: 'guide', axis, idx: st.guides[axis].length - 1, created: true};
        svg.setPointerCapture(e.pointerId);
        render();
        return;
      }
      if (guide && !st.pen && ['select', 'node', 'measure'].includes(st.tool)) {
        const [axis, idx] = guide.dataset.guide.split(':');
        st.drag = {kind: 'guide', axis, idx: Number(idx), created: false};
        svg.setPointerCapture(e.pointerId);
        return;
      }
    }
    if (st.crop) {
      const part = e.target.closest?.('[data-chandle]'), o = byId(st.crop.id);
      if (part && o) {
        st.drag = {kind: 'crop', handle: part.dataset.chandle, start: toLocal(o, p), orig: {...st.crop.rect}};
        svg.setPointerCapture(e.pointerId);
      }
      return;
    }
    if (st.tool === 'pen') {
      const q = snapPoint(p, e);
      if (penClick(q, e)) {
        st.drag = {kind: 'penhandle', idx: st.pen.nodes.length - 1};
        svg.setPointerCapture(e.pointerId);
      }
      return;
    }
    if (st.tool === 'text') { addText(p); return; }
    if (st.tool === 'measure') {
      const q = snapPoint(p, e);
      st.measure = [q, q];
      st.drag = {kind: 'measure'};
      svg.setPointerCapture(e.pointerId);
      renderUi();
      return;
    }
    if (st.tool === 'node') { nodePointerDown(e, p); return; }
    if (st.tool !== 'select') {
      const q = snapPoint(p, e);
      st.drag = {kind: 'draw', start: q, cur: q, shift: e.shiftKey};
      svg.setPointerCapture(e.pointerId);
      return;
    }
    const hit = hitTarget(e);
    if (hit.handle) {
      const o = selected()[0];
      st.drag = {kind: 'resize', handle: hit.handle, orig: {x: o.x, y: o.y, w: o.w, h: o.h}, id: o.id, moved: false};
    } else if (hit.obj && !hit.obj.locked) {
      const ids = expandGroups([hit.obj.id]);
      if (e.shiftKey) { for (const id of ids) st.sel.has(id) ? st.sel.delete(id) : st.sel.add(id); }
      else if (!st.sel.has(hit.obj.id)) st.sel = ids;
      changed(false);
      st.drag = {kind: 'move', start: p, origs: new Map(selected().map((o) => [o.id, [o.x, o.y]])), moved: false};
    } else {
      if (!e.shiftKey) st.sel = new Set();
      st.drag = {kind: 'box', start: p, box: [...p, ...p], base: new Set(st.sel)};
      changed(false);
    }
    svg.setPointerCapture(e.pointerId);
  });
  svg.addEventListener('pointermove', (e) => {
    const d = st.drag, p = point(e);
    st.cursor = p;
    if (st.pen && d?.kind !== 'penhandle') { st.pen.cursor = snapPoint(p, e); renderUi(); }
    else if (!d && st.rulers) renderUi();
    if (!d) return;
    if (d.kind === 'guide') {
      st.guides[d.axis][d.idx] = d.axis === 'x' ? p[0] : p[1];
      render();
      return;
    }
    if (d.kind === 'measure') {
      let q = snapPoint(p, e);
      if (e.shiftKey) q = angleSnap(st.measure[0], q);
      st.measure[1] = q;
      renderUi();
      return;
    }
    if (d.kind === 'penhandle') {
      const n = st.pen?.nodes[d.idx];
      if (n && Math.hypot(p[0] - n.p[0], p[1] - n.p[1]) > 3 * unit()) { n.o = [p[0] - n.p[0], p[1] - n.p[1]]; n.i = [-n.o[0], -n.o[1]]; n.s = true; }
      renderUi();
      return;
    }
    if (d.kind === 'node' || d.kind === 'hnd') { nodeDrag(d, p, e); return; }
    if (d.kind === 'crop') {
      const o = byId(st.crop?.id);
      if (!o) return;
      const lp = toLocal(o, p), f = st.crop.full, a = d.orig, min = 1;
      const clampv = (v, lo, hi) => Math.min(hi, Math.max(lo, v));
      let x1 = a.x, y1 = a.y, x2 = a.x + a.w, y2 = a.y + a.h;
      if (d.handle === 'move') {
        const dx = clampv(lp[0] - d.start[0], f.x - a.x, f.x + f.w - a.x - a.w), dy = clampv(lp[1] - d.start[1], f.y - a.y, f.y + f.h - a.y - a.h);
        x1 += dx; x2 += dx; y1 += dy; y2 += dy;
      } else {
        if (d.handle.includes('w')) x1 = clampv(lp[0], f.x, x2 - min);
        if (d.handle.includes('e')) x2 = clampv(lp[0], x1 + min, f.x + f.w);
        if (d.handle.includes('n')) y1 = clampv(lp[1], f.y, y2 - min);
        if (d.handle.includes('s')) y2 = clampv(lp[1], y1 + min, f.y + f.h);
      }
      st.crop.rect = {x: x1, y: y1, w: x2 - x1, h: y2 - y1};
      renderUi();
      renderProps();
      return;
    }
    if (d.kind === 'pan') {
      const k = unit();
      st.view.x = d.view.x - (e.clientX - d.start[0]) * k;
      st.view.y = d.view.y - (e.clientY - d.start[1]) * k;
      render();
    } else if (d.kind === 'draw') {
      d.cur = snapPoint(p, e); d.shift = e.shiftKey; renderDraft();
    } else if (d.kind === 'move') {
      let dx = p[0] - d.start[0], dy = p[1] - d.start[1];
      if (!d.moved && Math.hypot(dx, dy) < 1.5 * unit()) return;
      if (!d.moved) { checkpoint(); d.moved = true; }
      const list = selected();
      for (const o of list) { const [ox, oy] = d.origs.get(o.id); o.x = ox; o.y = oy; }
      const s = snapMove(list, dx, dy);
      for (const o of list) { const [ox, oy] = d.origs.get(o.id); o.x = ox + s.dx; o.y = oy + s.dy; }
      d.guides = s.guides;
      render();
    } else if (d.kind === 'resize') {
      const o = byId(d.id), a = d.orig;
      if (!d.moved) { checkpoint(); d.moved = true; }
      let x1 = a.x, y1 = a.y, x2 = a.x + a.w, y2 = a.y + a.h;
      if (d.handle.includes('w')) x1 = Math.min(p[0], x2 - 0.5); else x2 = Math.max(p[0], x1 + 0.5);
      if (d.handle.includes('n')) y1 = Math.min(p[1], y2 - 0.5); else y2 = Math.max(p[1], y1 + 0.5);
      if (st.lockRatio !== e.shiftKey && a.w > 0 && a.h > 0) {
        const ratio = a.w / a.h, w = x2 - x1, hh = y2 - y1;
        if (w / ratio > hh) { const nw = hh * ratio; if (d.handle.includes('w')) x1 = x2 - nw; else x2 = x1 + nw; }
        else { const nh = w / ratio; if (d.handle.includes('n')) y1 = y2 - nh; else y2 = y1 + nh; }
      }
      Object.assign(o, {x: x1, y: y1, w: x2 - x1, h: y2 - y1});
      render();
    } else if (d.kind === 'box') {
      d.box = [...d.start, ...p];
      const b = {x: Math.min(d.box[0], d.box[2]), y: Math.min(d.box[1], d.box[3]), w: Math.abs(d.box[2] - d.box[0]), h: Math.abs(d.box[3] - d.box[1])};
      const hits = st.objs.filter((o) => !o.hidden && !o.locked).filter((o) => {
        const r = bounds(o);
        return r.x >= b.x && r.y >= b.y && r.x + r.w <= b.x + b.w && r.y + r.h <= b.y + b.h;
      }).map((o) => o.id);
      st.sel = new Set([...d.base, ...expandGroups(hits)]);
      renderUi();
    }
  });
  svg.addEventListener('pointerup', (e) => {
    const d = st.drag;
    st.drag = null;
    if (!d) return;
    if (d.kind === 'guide') finishGuide(d, point(e));
    else if (d.kind === 'measure') { if (Math.hypot(st.measure[1][0] - st.measure[0][0], st.measure[1][1] - st.measure[0][1]) < 0.2) st.measure = null; renderUi(); }
    else if (d.kind === 'penhandle') renderUi();
    else if (d.kind === 'node' || d.kind === 'hnd') { st.snapHit = null; changed(d.moved); }
    else if (d.kind === 'crop') renderProps();
    else if (d.kind === 'draw') { st.snapHit = null; finishDraw(d); }
    else if (d.kind === 'move' || d.kind === 'resize') changed(d.moved);
    else if (d.kind === 'box') changed(false);
    else render();
    try { svg.releasePointerCapture(e.pointerId); } catch { /* ya liberado */ }
  });
  svg.addEventListener('dblclick', (e) => {
    if (st.pen) { finishPen(false); return; }
    if (Date.now() - (st.penDone ?? 0) < 500) return;   // el doble clic que terminó la pluma no abre los nodos
    const node = e.target.closest?.('[data-node]');
    if (st.tool === 'node' && node) { const [si, i] = node.dataset.node.split(':').map(Number); toggleSmooth(si, i); return; }
    if (st.tool === 'select') {
      const hit = hitTarget(e).obj;
      if (hit && isVector(hit) && !hit.locked) { st.sel = new Set([hit.id]); setTool('node'); }
    }
  });
  function finishGuide(d, p) {
    const list = st.guides[d.axis], v = st.view, T = RULER_SIZE * unit();
    const onRuler = st.rulers && (d.axis === 'x' ? p[0] < v.x + T : p[1] < v.y + T);
    const outside = d.axis === 'x' ? p[0] < v.x || p[0] > v.x + v.w : p[1] < v.y || p[1] > v.y + v.h;
    if (onRuler || outside) list.splice(d.idx, 1);
    else if ($('#ed-snap').checked) list[d.idx] = Math.round(list[d.idx] * 2) / 2;
    st.guides[d.axis] = list.filter((n, i, a) => a.indexOf(n) === i);
    changed();
  }
  // herramienta de nodos
  function nodePointerDown(e, p) {
    const o = nodeTool();
    const nd = e.target.closest?.('[data-node]'), hd = e.target.closest?.('[data-hnd]');
    if (o && hd) {
      const [si, i, kind] = hd.dataset.hnd.split(':');
      st.drag = {kind: 'hnd', s: Number(si), i: Number(i), which: kind, moved: false};
      svg.setPointerCapture(e.pointerId);
      return;
    }
    if (o && nd) {
      const [si, i] = nd.dataset.node.split(':').map(Number);
      st.nodeSel = {s: si, i};
      st.drag = {kind: 'node', s: si, i, moved: false};
      svg.setPointerCapture(e.pointerId);
      changed(false);
      return;
    }
    const hit = hitTarget(e).obj;
    if (o && hit?.id === o.id) {   // clic sobre el propio trazo: añade un nodo
      const near = nearestOnPath(o, p);
      if (near && near.d < 8 * unit()) { mutate(() => insertNode(o, near)); return; }
    }
    if (hit && isVector(hit) && !hit.locked) { st.sel = new Set([hit.id]); if (enterNodeEdit(hit)) { st.nodeSel = null; changed(false); } return; }
    st.nodeSel = null;
    changed(false);
  }
  function nodeDrag(d, p, e) {
    const o = nodeTool();
    if (!o) return;
    if (!d.moved) { checkpoint(); d.moved = true; }
    const wsubs = worldNodes(o), sub = wsubs[d.s], n = sub?.nodes[d.i];
    if (!n) return;
    if (d.kind === 'node') {
      const q = snapPoint(p, e);
      n.p = q;
    } else {
      const key = d.which, other = key === 'i' ? 'o' : 'i', vec = [p[0] - n.p[0], p[1] - n.p[1]];
      n[key] = vec;
      if (n.s && !e.altKey) n[other] = [-vec[0], -vec[1]];   // nodo suave: el asa opuesta es simétrica; Alt la deja libre
    }
    commitNodes(o, wsubs);
    render();
    renderProps();
  }
  svg.addEventListener('wheel', (e) => {
    e.preventDefault();
    zoom(e.deltaY < 0 ? 0.87 : 1.15, point(e));
  }, {passive: false});

  function draftBox(d) {
    let [x1, y1] = d.start, [x2, y2] = d.cur;
    if (d.shift) {
      if (st.tool === 'line') [x2, y2] = angleSnap([x1, y1], [x2, y2]);
      else { const s = Math.max(Math.abs(x2 - x1), Math.abs(y2 - y1)); x2 = x1 + Math.sign(x2 - x1 || 1) * s; y2 = y1 + Math.sign(y2 - y1 || 1) * s; }
    }
    return {x1, y1, x2, y2, x: Math.min(x1, x2), y: Math.min(y1, y2), w: Math.abs(x2 - x1), h: Math.abs(y2 - y1)};
  }
  function renderDraft() {
    renderUi();
    const d = st.drag;
    if (!d || d.kind !== 'draw') return;
    const b = draftBox(d), o = shapeFromDraft(b);
    if (!o) return;
    const node = shapeNode(o);
    node.setAttribute('opacity', '.7');
    layerUi.append(node);
    const u = unit();
    const label = st.tool === 'line' ? uiText`${fmt1(Math.hypot(b.x2 - b.x1, b.y2 - b.y1))} mm · ${fmt1(angleOf([b.x1, b.y1], [b.x2, b.y2]))}°` : `${fmt1(b.w)} × ${fmt1(b.h)} mm`;
    layerUi.append(hud(b.x + b.w / 2, b.y - 6 * u, label, u));
  }
  function shapeFromDraft(b) {
    const type = st.tool === 'rrect' ? 'rect' : st.tool;
    if (b.w < 0.5 && b.h < 0.5) return null;
    if (type === 'line') {
      const o = make('line', b.x, b.y, b.w, b.h, {subs: [{closed: false, pts: [[b.x1 < b.x2 ? 0 : 1, b.y1 < b.y2 ? 0 : 1], [b.x1 < b.x2 ? 1 : 0, b.y1 < b.y2 ? 1 : 0]]}]});
      return o;
    }
    if (b.w < 0.5 || b.h < 0.5) return null;
    return make(type, b.x, b.y, b.w, b.h, type === 'poly' ? {sides: 6} : type === 'star' ? {sides: 5, ratio: 0.5} : st.tool === 'rrect' ? {r: round(Math.min(b.w, b.h) * 0.25)} : {});
  }
  function finishDraw(d) {
    const o = shapeFromDraft(draftBox(d));
    if (!o) { render(); return; }
    mutate(() => { st.objs.push(o); st.sel = new Set([o.id]); });
    setTool('select');
  }

  // pluma
  function penClick(p, e) {   // true si se añadió un nodo (el arrastre posterior le da asas)
    if (!st.pen) st.pen = {nodes: [], cursor: null};
    const pen = st.pen, first = pen.nodes[0]?.p;
    if (first && pen.nodes.length > 2 && Math.hypot(p[0] - first[0], p[1] - first[1]) < 6 * unit()) { finishPen(true); return false; }
    if (e.detail > 1) { finishPen(false); return false; }
    pen.nodes.push({p, i: null, o: null, s: false});
    renderUi();
    return true;
  }
  function finishPen(closed) {
    const pen = st.pen;
    st.pen = null;
    st.penDone = Date.now();
    if (!pen || pen.nodes.length < 2) { render(); return; }
    const o = make('path', 0, 0, 1, 1, {subs: []});
    if (pen.nodes.some((n) => n.i || n.o)) commitNodes(o, [{closed, nodes: pen.nodes}]);
    else {
      const xs = pen.nodes.map((n) => n.p[0]), ys = pen.nodes.map((n) => n.p[1]);
      const x = Math.min(...xs), y = Math.min(...ys), w = Math.max(Math.max(...xs) - x, 0.001), hh = Math.max(Math.max(...ys) - y, 0.001);
      Object.assign(o, {x, y, w, h: hh, subs: [{closed, pts: pen.nodes.map((n) => [(n.p[0] - x) / w, (n.p[1] - y) / hh])}]});
    }
    mutate(() => { st.objs.push(o); st.sel = new Set([o.id]); });
    setTool('select');
  }

  // texto e imágenes
  const measure = document.createElement('canvas').getContext('2d');
  function measureText(o) {
    measure.font = `${o.bold ? 700 : 400} ${o.size}px ${fam(o)}`;
    const lines = o.text.split('\n');
    o.w = Math.max(1, ...lines.map((l) => measure.measureText(l).width + (o.spacing || 0) * l.length));
    o.h = Math.max(1, o.size * 1.2 * lines.length);
  }
  function addText(p) {
    const o = make('text', p[0], p[1], 10, 10, {text: uiText('Texto'), size: 10, bold: false, spacing: 0, font: 'Overpass'});
    measureText(o);
    mutate(() => { st.objs.push(o); st.sel = new Set([o.id]); });
    setTool('select');
    setTimeout(() => $('#ed-text-input')?.focus(), 0);
  }
  async function addImage(file) {
    const src = await new Promise((resolve, reject) => {
      const r = new FileReader();
      r.onload = () => resolve(r.result);
      r.onerror = reject;
      r.readAsDataURL(file);
    });
    const img = await new Promise((resolve, reject) => { const i = new Image(); i.onload = () => resolve(i); i.onerror = reject; i.src = src; });
    let w = Math.min(60, BED.w), hh = w * img.naturalHeight / img.naturalWidth, cx = BED.w / 2, cy = BED.h / 2;
    if (st.mask) {   // dentro de la superficie reconocida: centrada y sin pasar de su tamaño
      const xs = st.mask.map((p) => p[0]), ys = st.mask.map((p) => p[1]);
      const mw = Math.max(...xs) - Math.min(...xs), mh = Math.max(...ys) - Math.min(...ys);
      const k = Math.min(1, (mw * 0.9) / w, (mh * 0.9) / hh);
      w *= k; hh *= k;
      cx = (Math.max(...xs) + Math.min(...xs)) / 2; cy = (Math.max(...ys) + Math.min(...ys)) / 2;
    }
    const o = make('image', cx - w / 2, cy - hh / 2, w, hh, {src, name: file.name.replace(/\.[^.]+$/, '')});
    mutate(() => { st.objs.push(o); st.sel = new Set([o.id]); });
  }

  // importación SVG: cada forma se convierte en trazos en mm
  function parseLength(value) {
    const m = /^([\d.eE+-]+)\s*(px|mm|cm|in|pt)?$/.exec((value ?? '').trim());
    if (!m) return null;
    return Number(m[1]) * ({mm: 1, cm: 10, in: 25.4, pt: 25.4 / 72}[m[2]] ?? 25.4 / 96);
  }
  function importSvg(text, name) {
    const doc = new DOMParser().parseFromString(text, 'image/svg+xml');
    const root = doc.documentElement;
    if (root.localName !== 'svg' || doc.querySelector('parsererror')) throw new Error(uiText('El archivo no es un SVG válido.'));
    const host = h('div', {class: 'ed-offscreen'});
    const live = document.importNode(root, true);
    live.removeAttribute('width'); live.removeAttribute('height');
    live.querySelectorAll('script,foreignObject,style').forEach((n) => n.remove());
    host.append(live);
    document.body.append(host);
    try {
      const vb = (root.getAttribute('viewBox') ?? '').split(/[\s,]+/).map(Number);
      const wmm = parseLength(root.getAttribute('width')), hmm = parseLength(root.getAttribute('height'));
      let k = 25.4 / 96;
      if (vb.length === 4 && vb[2] > 0 && wmm) k = wmm / vb[2];
      else if (vb.length === 4 && vb[2] > 0 && hmm && vb[3] > 0) k = hmm / vb[3];
      const subs = [];
      live.querySelectorAll('path,rect,circle,ellipse,line,polyline,polygon').forEach((n) => {
        if (n.closest('defs,clipPath,mask,symbol')) return;
        const len = n.getTotalLength?.() ?? 0;
        if (!(len > 0)) return;
        const m = n.getCTM();
        const closed = n.localName === 'polygon' || ['rect', 'circle', 'ellipse'].includes(n.localName) || /z\s*$/i.test(n.getAttribute('d') ?? '');
        // Un path puede tener varios subtrazos: se muestrea por segmentos de d.
        const parts = n.localName === 'path' ? (n.getAttribute('d').match(/[Mm][^Mm]*/g) ?? []) : [null];
        for (const part of parts) {
          let target = n;
          if (part) {
            target = document.createElementNS(NS, 'path');
            target.setAttribute('d', part);
            if (parts.length > 1 && !/^M/.test(part)) continue;
            n.parentNode.append(target);
          }
          const L = target.getTotalLength();
          const steps = clamp(Math.ceil(L / 0.8), 2, 2000), pts = [];
          for (let i = 0; i <= steps; i++) {
            const q = target.getPointAtLength(L * i / steps), tp = new DOMPoint(q.x, q.y).matrixTransform(m ?? new DOMMatrix());
            pts.push([tp.x * k, tp.y * k]);
          }
          if (part) target.remove();
          if (pts.length > 1) subs.push({closed: closed || (part ? /z\s*$/i.test(part) : false), pts});
        }
      });
      if (!subs.length) throw new Error(uiText('El SVG no tiene trazos que se puedan procesar.'));
      const xs = subs.flatMap((s) => s.pts.map((q) => q[0])), ys = subs.flatMap((s) => s.pts.map((q) => q[1]));
      const x0 = Math.min(...xs), y0 = Math.min(...ys), w = Math.max(Math.max(...xs) - x0, 0.001), hh = Math.max(Math.max(...ys) - y0, 0.001);
      const scale = Math.min(1, (BED.w - 4) / w, (BED.h - 4) / hh);
      const o = make('path', (BED.w - w * scale) / 2, (BED.h - hh * scale) / 2, w * scale, hh * scale, {
        name: name.replace(/\.[^.]+$/, ''),
        subs: subs.map((s) => ({closed: s.closed, pts: s.pts.map(([px, py]) => [(px - x0) / w, (py - y0) / hh])})),
      });
      mutate(() => { st.objs.push(o); st.sel = new Set([o.id]); });
    } finally {
      host.remove();
    }
  }
  async function importFile(file) {
    try {
      if (/\.svg$/i.test(file.name)) importSvg(await file.text(), file.name);
      else if (/\.(png|jpe?g|gif|bmp|webp)$/i.test(file.name)) await addImage(file);
      else throw new Error(uiText('Formato no admitido. Usa SVG, PNG, JPG, GIF, BMP o WEBP.'));
    } catch (error) {
      alert(error.message || uiText('No pude importar el archivo.'));
    }
  }
  $('#ed-import').addEventListener('change', async (e) => {
    const f = e.target.files[0];
    e.target.value = '';
    if (f) await importFile(f);
  });
  const stage = $('.ed-stage');
  stage.addEventListener('dragover', (e) => e.preventDefault());
  stage.addEventListener('drop', async (e) => {
    e.preventDefault();
    for (const f of e.dataTransfer.files) await importFile(f);
  });

  // ---------------------------------------------------------------- zoom
  function zoom(factor, center = [st.view.x + st.view.w / 2, st.view.y + st.view.h / 2]) {
    const w = clamp(st.view.w * factor, 8, BED.w * 4), k = w / st.view.w;
    st.view = {x: center[0] - (center[0] - st.view.x) * k, y: center[1] - (center[1] - st.view.y) * k, w, h: st.view.h * k};
    render();
  }
  function fit() {
    const {width, height} = svg.getBoundingClientRect();
    const pad = st.rulers ? RULER_SIZE * Math.max(BED.w / Math.max(width - RULER_SIZE, 1), BED.h / Math.max(height - RULER_SIZE, 1)) : 0;
    const inset = width > RULER_SIZE && height > RULER_SIZE ? pad : RULER_SIZE;
    st.view = {x: -inset, y: -inset, w: BED.w + inset, h: BED.h + inset};
    render();
  }
  $('#ed-zoom-in').addEventListener('click', () => zoom(0.8));
  $('#ed-zoom-out').addEventListener('click', () => zoom(1.25));
  $('#ed-zoom-fit').addEventListener('click', fit);
  for (const id of ['#ed-grid', '#ed-snap']) $(id).addEventListener('change', render);
  $('#ed-bg-show').addEventListener('change', syncBackground);
  function syncBackground() {
    const photo = $('#design-photo'), bg = $('#ed-bg');
    const src = st.photo || (photo && !photo.hidden && photo.getAttribute('src'));
    const ok = $('#ed-bg-show').checked && src;
    bg.toggleAttribute('hidden', !ok);
    if (ok) bg.setAttribute('href', src);
  }
  $('#ed-photo').addEventListener('click', () => {
    const button = $('#design-photo-button');
    if (button.disabled) return;
    st.expectPhoto = true;
    button.click();
  });
  async function adoptPhoto() {
    const photo = $('#design-photo'), src = photo.getAttribute('src');
    if (!st.expectPhoto || photo.hidden || !src) return;
    st.expectPhoto = false;
    await photo.decode().catch(() => {});
    const canvas = h('canvas', {width: 864, height: 678});
    canvas.getContext('2d').drawImage(photo, 0, 0, 864, 678);
    st.photo = canvas.toDataURL('image/jpeg', 0.85);
    changed();
    syncBackground();
  }
  new MutationObserver(() => { syncBackground(); adoptPhoto(); }).observe($('#design-photo'), {attributes: true, attributeFilter: ['src', 'hidden']});
  $('#ed-mix').addEventListener('input', (e) => { st.mix = Number(e.target.value) / 100; renderMask(); render(); });

  // ---------------------------------------------------------------- operaciones sobre la selección
  function alignTo(kind) {
    const list = selected().filter((o) => !o.locked);
    if (!list.length) return;
    const ref = list.length > 1 ? selBounds(list) : {x: 0, y: 0, w: BED.w, h: BED.h};
    mutate(() => {
      for (const o of list) {
        const b = bounds(o);
        if (kind === 'left') o.x += ref.x - b.x;
        if (kind === 'right') o.x += ref.x + ref.w - b.x - b.w;
        if (kind === 'hcenter') o.x += ref.x + ref.w / 2 - b.x - b.w / 2;
        if (kind === 'top') o.y += ref.y - b.y;
        if (kind === 'bottom') o.y += ref.y + ref.h - b.y - b.h;
        if (kind === 'vcenter') o.y += ref.y + ref.h / 2 - b.y - b.h / 2;
        if (kind === 'center') { o.x += ref.x + ref.w / 2 - b.x - b.w / 2; o.y += ref.y + ref.h / 2 - b.y - b.h / 2; }
      }
    });
  }
  function distribute(axis) {
    const list = selected().filter((o) => !o.locked);
    if (list.length < 3) return;
    const key = axis === 'h' ? 'x' : 'y', size = axis === 'h' ? 'w' : 'h';
    const sorted = list.map((o) => ({o, b: bounds(o)})).sort((a, b) => a.b[key] - b.b[key]);
    const first = sorted[0].b[key], last = sorted.at(-1).b[key] + sorted.at(-1).b[size];
    const gap = (last - first - sorted.reduce((s, i) => s + i.b[size], 0)) / (sorted.length - 1);
    mutate(() => {
      let pos = first;
      for (const {o, b} of sorted) { o[key] += pos - b[key]; pos += b[size] + gap; }
    });
  }
  function arrange(kind) {
    const ids = new Set(selected().map((o) => o.id));
    if (!ids.size) return;
    mutate(() => {
      const picked = st.objs.filter((o) => ids.has(o.id)), rest = st.objs.filter((o) => !ids.has(o.id));
      if (kind === 'front') st.objs = [...rest, ...picked];
      else if (kind === 'back') st.objs = [...picked, ...rest];
      else {
        const list = [...st.objs], step = kind === 'forward' ? 1 : -1;
        for (const o of (step > 0 ? picked.reverse() : picked)) {
          const i = list.indexOf(o), j = clamp(i + step, 0, list.length - 1);
          [list[i], list[j]] = [list[j], list[i]];
        }
        st.objs = list;
      }
    });
  }
  const duplicate = () => {
    const list = selected();
    if (!list.length) return;
    mutate(() => {
      const map = new Map(), copies = list.map((o) => {
        const c = JSON.parse(JSON.stringify(o));
        c.id = uid(); c.x += 5; c.y += 5; c.name = o.name + ' copia';
        if (o.group) { if (!map.has(o.group)) map.set(o.group, uid()); c.group = map.get(o.group); }
        return c;
      });
      st.objs.push(...copies);
      st.sel = new Set(copies.map((c) => c.id));
    });
  };
  function ask(message, fallback, count) {
    const raw = prompt(message, fallback);
    if (raw == null) return null;
    const nums = raw.split(/[,;\s]+/).filter(Boolean).map(Number);
    return nums.length >= count && nums.every(Number.isFinite) ? nums : (alert(uiText('Escribe los números separados por comas.')), null);
  }
  function gridArray() {
    const list = selected();
    if (!list.length) return;
    const v = ask(uiText('Columnas, filas, separación X (mm), separación Y (mm)'), '3,3,5,5', 4);
    if (!v) return;
    const [cols, rows, gx, gy] = [clamp(Math.round(v[0]), 1, 30), clamp(Math.round(v[1]), 1, 30), v[2], v[3]], b = selBounds(list);
    if (cols * rows * list.length > 400) { alert(uiText('La matriz tendría demasiados objetos (máximo 400).')); return; }
    mutate(() => {
      const added = [];
      for (let r = 0; r < rows; r++) for (let c = 0; c < cols; c++) {
        if (!r && !c) continue;
        const map = new Map();
        for (const o of list) {
          const k = JSON.parse(JSON.stringify(o));
          k.id = uid(); k.x += c * (b.w + gx); k.y += r * (b.h + gy);
          if (o.group) { const key = `${o.group}${r}:${c}`; if (!map.has(key)) map.set(key, uid()); k.group = map.get(key); }
          added.push(k);
        }
      }
      st.objs.push(...added);
      st.sel = new Set([...st.sel, ...added.map((o) => o.id)]);
    });
  }
  function circularArray() {
    const list = selected();
    if (!list.length) return;
    const v = ask(uiText('Copias en total, radio (mm), ángulo total (°)'), '6,30,360', 3);
    if (!v) return;
    const n = clamp(Math.round(v[0]), 2, 100), radius = v[1], total = v[2], b = selBounds(list);
    const cx = b.x + b.w / 2, cy = b.y + b.h / 2 + radius;
    const step = (Math.abs(total) >= 360 ? 360 : total) / (Math.abs(total) >= 360 ? n : n - 1);
    mutate(() => {
      const added = [];
      for (let i = 1; i < n; i++) {
        const a = step * i * Math.PI / 180, map = new Map();
        for (const o of list) {
          const k = JSON.parse(JSON.stringify(o)), ox = o.x + o.w / 2 - cx, oy = o.y + o.h / 2 - cy;
          const nx = cx + ox * Math.cos(a) - oy * Math.sin(a), ny = cy + ox * Math.sin(a) + oy * Math.cos(a);
          k.id = uid(); k.x = nx - o.w / 2; k.y = ny - o.h / 2; k.rot = (((o.rot || 0) + step * i) % 360 + 360) % 360;
          if (o.group) { const key = `${o.group}${i}`; if (!map.has(key)) map.set(key, uid()); k.group = map.get(key); }
          added.push(k);
        }
      }
      st.objs.push(...added);
      st.sel = new Set([...st.sel, ...added.map((o) => o.id)]);
    });
  }
  const remove = () => {
    if (!st.sel.size) return;
    mutate(() => { st.objs = st.objs.filter((o) => !st.sel.has(o.id) || o.locked); st.sel = new Set(); });
  };
  function copy() { st.clipboard = JSON.stringify(selected()); }
  function paste() {
    if (!st.clipboard) return;
    mutate(() => {
      const map = new Map(), copies = JSON.parse(st.clipboard).map((c) => {
        c.id = uid(); c.x += 5; c.y += 5;
        if (c.group) { if (!map.has(c.group)) map.set(c.group, uid()); c.group = map.get(c.group); }
        return c;
      });
      st.objs.push(...copies);
      st.sel = new Set(copies.map((c) => c.id));
    });
  }
  function group() {
    const list = selected();
    if (list.length < 2) return;
    const gid = uid();
    mutate(() => list.forEach((o) => { o.group = gid; }));
  }
  const ungroup = () => mutate(() => selected().forEach((o) => { o.group = null; }));
  const toggle = (prop) => {
    const list = selected();
    if (!list.length) return;
    const value = !list.every((o) => o[prop]);
    mutate(() => list.forEach((o) => { o[prop] = value; }));
    if (prop === 'hidden' || prop === 'locked') { st.sel = new Set([...st.sel].filter((id) => !byId(id)[prop])); changed(false); }
  };
  function reflect(axis) {
    mutate(() => selected().forEach((o) => { if (axis === 'h') o.fx = !o.fx; else o.fy = !o.fy; }));
  }

  // ---------------------------------------------------------------- panel de propiedades
  function numberField(label, value, onChange, opts = {}) {
    const input = h('input', {type: 'number', value: Number.isFinite(value) ? round(value) : '', step: opts.step ?? 0.1, min: opts.min, max: opts.max, disabled: opts.disabled});
    input.addEventListener('change', () => { const n = input.valueAsNumber; if (Number.isFinite(n)) onChange(n); else renderProps(); });
    return h('label', {class: 'ed-field'}, label, input);
  }
  const btn = (label, onclick, title, disabled = false) => h('button', {type: 'button', class: 'secondary ed-small', onclick, title: title ?? label, disabled}, label);

  function adjustControls(o) {
    let dragging = false;
    const a = () => (o.adj ??= {b: 0, c: 0, inv: false});
    const slider = (label, key) => {
      const out = h('output', {}, String(o.adj?.[key] ?? 0));
      const input = h('input', {type: 'range', min: -100, max: 100, step: 1, value: o.adj?.[key] ?? 0, 'aria-label': label});
      input.addEventListener('input', () => {
        if (!dragging) { checkpoint(); dragging = true; }
        a()[key] = Number(input.value);
        out.textContent = input.value;
        render();
      });
      input.addEventListener('change', () => { dragging = false; changed(); });
      return h('label', {class: 'ed-field ed-range'}, h('span', {}, label, ' ', out), input);
    };
    const inv = h('input', {type: 'checkbox', checked: Boolean(o.adj?.inv)});
    inv.addEventListener('change', () => mutate(() => { a().inv = inv.checked; }));
    return h('div', {class: 'ed-adjust'},
      slider(uiText('Brillo'), 'b'), slider(uiText('Contraste'), 'c'),
      h('label', {class: 'ed-check'}, inv, h('span', {}, uiText('Invertir (lo claro se graba)'))),
      btn(uiText('Restablecer ajustes'), () => mutate(() => { delete o.adj; }), uiText('Volver a la imagen original'), !hasAdj(o)));
  }
  function cropPanel() {
    const k = st.crop, o = byId(k.id), r = k.rect;
    const kids = [h('div', {class: 'inspector-top'}, h('h2', {}, uiText('Recortar imagen')), h('p', {}, `${o.name}`))];
    kids.push(h('div', {class: 'ed-body'},
      h('p', {class: 'machine-note'}, uiText`Queda ${fmt.format(r.w)} × ${fmt.format(r.h)} mm de ${fmt.format(k.full.w)} × ${fmt.format(k.full.h)} mm. Lo oscuro se descarta.`),
      h('div', {class: 'ed-btns ed-btns-tight'}, btn(uiText('Aplicar recorte'), applyCrop, uiText('Intro')), btn(uiText('Cancelar'), cancelCrop, 'Esc'),
        btn(uiText('Restablecer'), () => { st.crop.rect = {...st.crop.full}; renderUi(); renderProps(); }, uiText('Recuperar toda la imagen')))));
    props.replaceChildren(...kids);
  }
  function renderProps() {
    if (st.crop && byId(st.crop.id)) { cropPanel(); return; }
    const list = selected();
    const kids = [];
    kids.push(h('div', {class: 'inspector-top'}, h('h2', {}, list.length ? (list.length > 1 ? `${list.length} objetos` : list[0].name) : uiText('Propiedades')),
      h('p', {}, list.length ? '' : uiText('Selecciona un objeto o elige una herramienta a la izquierda.'))));
    if (!list.length) {
      kids.push(h('div', {class: 'ed-body'}, h('p', {class: 'machine-note'}, uiText`Lienzo de ${BED.w} × ${BED.h} mm. Los objetos se procesan por trabajos: pulsa «Procesar» cuando termines.`), ...toolsPanel()));
      props.replaceChildren(...kids);
      return;
    }
    const one = list.length === 1 ? list[0] : null, b = selBounds(list), locked = list.every((o) => o.locked);
    const body = [];
    body.push(h('div', {class: 'ed-row'},
      numberField('X (mm)', b.x, (v) => mutate(() => list.forEach((o) => { o.x += v - b.x; }))),
      numberField(uiText('Y (mm)'), b.y, (v) => mutate(() => list.forEach((o) => { o.y += v - b.y; })))));
    if (one) {
      const ratio = one.w / one.h;
      const sizeRow = h('div', {class: 'ed-row'},
        numberField(uiText('Ancho (mm)'), one.w, (v) => mutate(() => { one.w = Math.max(0.1, v); if (st.lockRatio && ratio) one.h = one.w / ratio; }), {min: 0.1, disabled: one.type === 'text'}),
        numberField(uiText('Alto (mm)'), one.h, (v) => mutate(() => { one.h = Math.max(0.1, v); if (st.lockRatio && ratio) one.w = one.h * ratio; }), {min: 0.1, disabled: one.type === 'text'}));
      body.push(sizeRow);
      const lock = h('input', {type: 'checkbox', checked: st.lockRatio});
      lock.addEventListener('change', () => { st.lockRatio = lock.checked; });
      body.push(h('label', {class: 'ed-check'}, lock, h('span', {}, uiText('Mantener proporción'))));
      body.push(numberField(uiText('Giro (°)'), one.rot, (v) => mutate(() => { one.rot = ((v % 360) + 360) % 360; }), {step: 1}));
      if (one.type === 'rect') body.push(numberField(uiText('Radio de esquina (mm)'), one.r, (v) => mutate(() => { one.r = Math.max(0, v); }), {min: 0}));
      if (one.type === 'poly' || one.type === 'star' || (one.type === 'path' && one.subs.every((sb) => !sb.nodes && sb.pts.length <= 80)))
        body.push(numberField(uiText('Redondear esquinas (mm)'), one.cr || 0, (v) => mutate(() => { one.cr = Math.max(0, v); }), {min: 0}));
      if (one.type === 'line' && one.subs.length === 1 && one.subs[0].pts && !one.subs[0].nodes) body.push(...lineFields(one));
      if (isVector(one) && !one.locked && st.tool !== 'node') body.push(btn(uiText('Editar nodos…'), () => { st.sel = new Set([one.id]); setTool('node'); }, uiText('Convierte la forma en un trazo editable (A)')));
      if (st.tool === 'node') body.push(...nodeFields());
      if (one.type === 'poly' || one.type === 'star')
        body.push(numberField(one.type === 'star' ? uiText('Puntas') : uiText('Lados'), one.sides, (v) => mutate(() => { one.sides = clamp(Math.round(v), 3, 24); }), {step: 1, min: 3, max: 24}));
      if (one.type === 'star') body.push(numberField(uiText('Profundidad (0,1–0,95)'), one.ratio, (v) => mutate(() => { one.ratio = clamp(v, 0.1, 0.95); }), {step: 0.05, min: 0.1, max: 0.95}));
      if (one.type === 'text') {
        const ta = h('textarea', {id: 'ed-text-input', rows: 3, maxlength: 400});
        ta.value = one.text;
        ta.addEventListener('input', () => { one.text = ta.value || ' '; measureText(one); render(); });
        ta.addEventListener('change', () => { mutate(() => {}); });
        body.push(h('label', {class: 'ed-field'}, uiText('Texto'), ta));
        body.push(fontField(one));
        body.push(h('div', {class: 'ed-row'},
          numberField(uiText('Tamaño (mm)'), one.size, (v) => mutate(() => { one.size = clamp(v, 1, 200); measureText(one); }), {min: 1, max: 200}),
          numberField(uiText('Espaciado (mm)'), one.spacing || 0, (v) => mutate(() => { one.spacing = clamp(v, -2, 20); measureText(one); }))));
        const bold = h('input', {type: 'checkbox', checked: Boolean(one.bold)});
        bold.addEventListener('change', () => mutate(() => { one.bold = bold.checked; measureText(one); }));
        body.push(h('label', {class: 'ed-check'}, bold, h('span', {}, uiText('Negrita'))));
        body.push(h('p', {class: 'machine-note'}, uiText('El texto se graba como imagen. No se puede cortar como vector.')));
      }
    }
    if (one?.type === 'image') {
      body.push(h('div', {class: 'ed-sep'}, uiText('Imagen')));
      body.push(h('div', {class: 'ed-btns ed-btns-tight'}, btn(uiText('Recortar…'), () => startCrop(one), uiText('Recortar la imagen'), one.locked),
        btn(uiText('Quitar recorte'), () => clearCrop(one), uiText('Volver a la imagen completa'), !one.crop)));
      const clip = h('input', {type: 'checkbox', checked: Boolean(one.clipMask), disabled: !st.mask});
      clip.addEventListener('change', () => mutate(() => { one.clipMask = clip.checked; }));
      body.push(adjustControls(one));
      body.push(h('label', {class: 'ed-check', title: st.mask ? '' : uiText('Haz una foto de la mesa y marca la máscara en el asistente para usarlo')}, clip,
        h('span', {}, uiText('Recortar a la máscara: lo que salga no se graba'))));
    }
    // operación
    const ops = list.filter((o) => isVector(o) || isBitmap(o));
    if (ops.length) {
      const first = ops[0].op, allSame = ops.every((o) => o.op.mode === first.mode);
      const mode = h('select', {});
      const modes = ops.some(isBitmap) ? ['engrave', 'color'] : ops.some((o) => o.type === 'image') ? ['engrave', 'color'] : ['cut', 'engrave'];
      for (const m of modes) mode.append(h('option', {value: m, selected: allSame && first.mode === m}, OPS[m]));
      if (!allSame) mode.prepend(h('option', {value: '', selected: true}, uiText('Varias')));
      mode.addEventListener('change', () => { if (mode.value) mutate(() => ops.forEach((o) => { o.op = {...defaultOp(mode.value), ...(mode.value === 'color' ? {} : {}), mode: mode.value}; })); });
      body.push(h('div', {class: 'ed-sep'}, uiText('Qué hará la M2')), h('label', {class: 'ed-field'}, uiText('Operación'), mode));
      if (allSame && first.mode !== 'color') {
        body.push(h('div', {class: 'ed-row'},
          numberField(uiText('Potencia (%)'), first.power, (v) => mutate(() => ops.forEach((o) => { o.op.power = clamp(v, 1, first.mode === 'cut' ? 100 : 60); })), {step: 1, min: 1, max: 100}),
          numberField(uiText('Rapidez (mm/s)'), first.speed, (v) => mutate(() => ops.forEach((o) => { o.op.speed = clamp(v, first.mode === 'cut' ? 3 : 8, 100); })), {step: 1, min: 3, max: 100})));
        body.push(numberField(uiText('Pasadas'), first.passes, (v) => mutate(() => ops.forEach((o) => { o.op.passes = clamp(Math.round(v), 1, 10); })), {step: 1, min: 1, max: 10}));
        body.push(presetRow(ops));
      } else if (allSame) body.push(h('p', {class: 'machine-note'}, uiText('El color usa los parámetros calibrados del módulo de tinta.')));
    }
    kids.push(h('div', {class: 'ed-body'}, ...body));
    kids.push(h('div', {class: 'ed-body'}, ...toolsPanel()));
    kids.push(h('div', {class: 'ed-sep'}, uiText('Alinear')));
    kids.push(h('div', {class: 'ed-btns'}, ...[['left', uiText('Izq.')], ['hcenter', uiText('Centro H')], ['right', uiText('Der.')], ['top', uiText('Arriba')], ['vcenter', uiText('Centro V')], ['bottom', uiText('Abajo')], ['center', uiText('Centro')]].map(([k, l]) => btn(l, () => alignTo(k), uiText`Alinear: ${l}`, locked))));
    kids.push(h('div', {class: 'ed-btns'}, btn(uiText('Distribuir H'), () => distribute('h'), uiText('Distribuir horizontalmente'), list.length < 3), btn(uiText('Distribuir V'), () => distribute('v'), uiText('Distribuir verticalmente'), list.length < 3)));
    kids.push(h('div', {class: 'ed-sep'}, uiText('Ordenar y editar')));
    kids.push(h('div', {class: 'ed-btns'}, btn(uiText('Al frente'), () => arrange('front')), btn(uiText('Adelante'), () => arrange('forward')), btn(uiText('Atrás'), () => arrange('backward')), btn(uiText('Al fondo'), () => arrange('back'))));
    kids.push(h('div', {class: 'ed-btns'}, btn(uiText('Reflejar H'), () => reflect('h')), btn(uiText('Reflejar V'), () => reflect('v')), btn(uiText('Agrupar'), group, uiText('Agrupar (Ctrl+G)'), list.length < 2),
      btn(uiText('Desagrupar'), ungroup, uiText('Desagrupar (Ctrl+Mayús+G)'), !list.some((o) => o.group)), btn(uiText('Duplicar'), duplicate), btn(uiText('Matriz'), gridArray, uiText('Matriz de cuadrícula')), btn(uiText('Matriz circular'), circularArray), btn(uiText('Eliminar'), remove, uiText('Eliminar (Supr)'))));
    props.replaceChildren(...kids);
  }

  // ---------------------------------------------------------------- líneas, despiece y ajuste a la superficie
  function setLine(o, a, b) {
    Object.assign(o, {x: Math.min(a[0], b[0]), y: Math.min(a[1], b[1]), w: Math.abs(b[0] - a[0]), h: Math.abs(b[1] - a[1]), rot: 0, fx: false, fy: false});
    o.subs = [{closed: false, pts: [[a[0] <= b[0] ? 0 : 1, a[1] <= b[1] ? 0 : 1], [a[0] <= b[0] ? 1 : 0, a[1] <= b[1] ? 1 : 0]]}];
  }
  function lineFields(o) {
    const [a, b] = worldSubs(o)[0].pts, len = Math.hypot(b[0] - a[0], b[1] - a[1]), ang = angleOf(a, b);
    const apply = (na, nb) => mutate(() => setLine(o, na, nb));
    const polar = (l, deg) => [a[0] + l * Math.cos(deg * Math.PI / 180), a[1] + l * Math.sin(deg * Math.PI / 180)];
    return [h('div', {class: 'ed-sep'}, uiText('Línea')),
      h('div', {class: 'ed-row'}, numberField(uiText('Inicio X'), a[0], (v) => apply([v, a[1]], b)), numberField(uiText('Inicio Y'), a[1], (v) => apply([a[0], v], b))),
      h('div', {class: 'ed-row'}, numberField(uiText('Fin X'), b[0], (v) => apply(a, [v, b[1]])), numberField(uiText('Fin Y'), b[1], (v) => apply(a, [b[0], v]))),
      h('div', {class: 'ed-row'}, numberField(uiText('Longitud (mm)'), len, (v) => apply(a, polar(Math.max(0.1, v), ang)), {min: 0.1}),
        numberField(uiText('Ángulo (°)'), ang, (v) => apply(a, polar(len, v)), {step: 1})),
      h('p', {class: 'machine-note'}, uiText('Ángulo: 0° apunta a la derecha y crece hacia abajo. Mayús al dibujar fuerza saltos de 15°.'))];
  }
  function nodeFields() {
    const o = nodeTool();
    if (!o) return [];
    const sel = st.nodeSel, wsubs = worldNodes(o), n = sel && wsubs[sel.s]?.nodes[sel.i];
    const out = [h('div', {class: 'ed-sep'}, uiText('Nodos'))];
    if (n) {
      const set = (idx, v) => { const ws = worldNodes(o); ws[sel.s].nodes[sel.i].p[idx] = v; mutate(() => commitNodes(o, ws)); };
      out.push(h('div', {class: 'ed-row'}, numberField(uiText('Nodo X'), n.p[0], (v) => set(0, v)), numberField(uiText('Nodo Y'), n.p[1], (v) => set(1, v))));
      out.push(h('div', {class: 'ed-btns ed-btns-tight'}, btn(n.s || n.i || n.o ? uiText('Hacer esquina') : uiText('Hacer curva'), () => toggleSmooth(sel.s, sel.i)), btn(uiText('Eliminar nodo'), deleteNode, uiText('Supr'))));
    } else out.push(h('p', {class: 'machine-note'}, uiText('Haz clic en un nodo para moverlo con precisión. Clic sobre el trazo añade uno.')));
    out.push(h('div', {class: 'ed-btns ed-btns-tight'}, btn(uiText('Todo curvas'), () => nodeSetAll(true)), btn(uiText('Todo esquinas'), () => nodeSetAll(false)),
      btn(o.subs.every((sb) => sb.closed) ? uiText('Abrir trazo') : uiText('Cerrar trazo'), toggleClosed), btn(uiText('Terminar'), () => setTool('select'), 'Esc')));
    return out;
  }
  const mm = (v) => Math.round(v * 1000) / 1000;
  function divisionRegion() {
    const {x, y, w, h} = st.division;
    const source = st.division.source === 'auto' && st.mask ? 'mask' : st.division.source;
    if (source === 'manual') return {x, y, w, h, label: uiText('medidas manuales')};
    if (source === 'selected' && !st.sel.size) return {error: uiText('Selecciona un objeto para usarlo como zona.')};
    if (source === 'mask' && !st.mask) return {error: uiText('Marca la superficie o elige otra zona.')};
    if (st.division.mode === 'lines' && source === 'mask' && st.mask.length === 4) {
      const corners = st.mask;
      if (!corners.every(([x, y], i) => {
        const [bx, by] = corners[(i + 1) % 4], [cx, cy] = corners[(i + 2) % 4];
        return (bx - x) * (cy - by) - (by - y) * (cx - bx) > 0;
      })) return {error: uiText('Coloca las cuatro esquinas de la máscara en orden, sin cruzarlas.')};
      const [tl, tr, br, bl] = corners;
      const dist = (a, b) => Math.hypot(a[0] - b[0], a[1] - b[1]);
      return {x: 0, y: 0, w: (dist(tl, tr) + dist(bl, br)) / 2, h: (dist(tl, bl) + dist(tr, br)) / 2,
        corners, label: uiText('bordes de la superficie')};
    }
    return regionBounds(source);
  }
  function regionBounds(which) {
    const list = selected();
    if ((which === 'selected' || which === 'auto') && list.length) return {...selBounds(list), label: uiText('la selección')};
    if ((which === 'mask' || which === 'auto') && st.mask) {
      const xs = st.mask.map((q) => q[0]), ys = st.mask.map((q) => q[1]);
      return {x: Math.min(...xs), y: Math.min(...ys), w: Math.max(...xs) - Math.min(...xs), h: Math.max(...ys) - Math.min(...ys), label: uiText('rectángulo que abarca la superficie')};
    }
    return {x: 0, y: 0, w: BED.w, h: BED.h, label: uiText('todo el lienzo')};
  }
  // El borrador y los objetos definitivos comparten las mismas coordenadas en mm.
  const canExtendDivision = (d) => d.mode === 'lines' && !d.border && d.margin === 0;

  function divisionLayout(src) {
    if (src.error) return {error: src.error};
    const d = st.division, m = Math.max(0, d.margin), separate = d.mode === 'pieces';
    const gap = separate ? Math.max(0, d.gap) : 0;
    const x0 = src.x + m, y0 = src.y + m, W = src.w - 2 * m, H = src.h - 2 * m;
    const cols = clamp(Math.round(d.cols), 1, 40), rows = clamp(Math.round(d.rows), 1, 40);
    if (!W || !H || W < 0 || H < 0) return {error: uiText('La zona no tiene espacio para ese margen.')};
    if (!separate && cols === 1 && rows === 1 && !d.border) return {error: uiText('Añade una fila o columna, o marca «Cortar el contorno».')};
    if (separate && cols * rows > 400) return {error: uiText('Reduce las filas o columnas: el máximo es de 400 piezas.')};
    if (separate && cols * rows > 1 && !gap) return {error: uiText('Pon un hueco entre piezas o usa «Cortes compartidos» para evitar repasar los bordes.')};
    const cw = (W - gap * (cols - 1)) / cols, ch = (H - gap * (rows - 1)) / rows;
    if (cw < 1 || ch < 1) return {error: uiText('Cada pieza debe medir al menos 1 mm por lado. Reduce el margen, el hueco o el número de piezas.')};
    const mapPoint = src.corners ? ([x, y]) => lerp(lerp(src.corners[0], src.corners[1], x / src.w),
      lerp(src.corners[3], src.corners[2], x / src.w), y / src.h) : (p) => p;
    const outline = [[x0, y0], [x0 + W, y0], [x0 + W, y0 + H], [x0, y0 + H]].map(mapPoint);
    const shapes = [];
    const rect = (name, x, y, w, h) => ({name, x, y, w, h, type: 'rect', r: separate ? clamp(d.r, 0, Math.min(w, h) / 2) : 0});
    const line = (name, a, b) => ({name, a: mapPoint(a), b: mapPoint(b), type: 'line'});
    if (separate) {
      for (let j = 0; j < rows; j++) for (let i = 0; i < cols; i++)
        shapes.push(rect(uiText`Pieza ${j * cols + i + 1}`, x0 + i * (cw + gap), y0 + j * (ch + gap), cw, ch));
    } else {
      for (let i = 1; i < cols; i++) {
        const x = x0 + i * cw;
        shapes.push(line(uiText`Corte vertical ${i}`, [x, y0], [x, y0 + H]));
      }
      for (let j = 1; j < rows; j++) {
        const y = y0 + j * ch;
        shapes.push(line(uiText`Corte horizontal ${j}`, [x0, y], [x0 + W, y]));
      }
      if (d.border) shapes.push(src.corners ? {type: 'path', name: uiText('Contorno'), pts: outline} : rect(uiText('Contorno'), x0, y0, W, H));
    }
    const extension = canExtendDivision(d) ? d.extension : 0;
    const overhangs = [];
    if (extension > 0) {
      const inBed = ([x, y]) => x >= 0 && x <= BED.w && y >= 0 && y <= BED.h;
      for (const line of shapes) {
        const {a, b} = line;
        const dx = b[0] - a[0], dy = b[1] - a[1];
        const scale = extension / Math.hypot(dx, dy);
        line.a = [a[0] - dx * scale, a[1] - dy * scale];
        line.b = [b[0] + dx * scale, b[1] + dy * scale];
        if (!inBed(line.a) || !inBed(line.b)) {
          return {error: uiText('La extensión se sale de la mesa. Reduce los milímetros o coloca la hoja más hacia el centro.')};
        }
        overhangs.push({pts: [line.a, a], closed: false}, {pts: [b, line.b], closed: false});
      }
    }
    return {shapes, outline, overhangs, cw, ch, count: cols * rows};
  }
  function renderDivisionPreview(u) {
    const layout = divisionLayout(divisionRegion());
    if (layout.error) return;
    const paths = layout.shapes.map((s) => {
      if (s.type === 'line') return pathData([{pts: [s.a, s.b], closed: false}]);
      if (s.type === 'path') return pathData([{pts: s.pts, closed: true}]);
      return pathData(localSubs(s).map((sub) => ({...sub, pts: sub.pts.map(([x, y]) => [x + s.x, y + s.y])})));
    });
    layerUi.append(el('g', {class: 'ed-division-preview', 'pointer-events': 'none', 'aria-hidden': 'true'},
      el('path', {d: pathData([{pts: layout.outline, closed: true}]), fill: 'none', stroke: '#b9d5e4', 'stroke-width': u, 'stroke-dasharray': `${4 * u} ${4 * u}`}),
      el('path', {d: paths.join(''), fill: 'none', stroke: '#112737', 'stroke-width': 4 * u}),
      el('path', {d: paths.join(''), fill: 'none', stroke: '#57e6f3', 'stroke-width': 1.6 * u}),
      el('path', {d: pathData(layout.overhangs), fill: 'none', stroke: '#f4c20d', 'stroke-width': 2 * u})));
  }
  function divide() {
    const layout = divisionLayout(divisionRegion());
    if (layout.error) return;
    const group = uid();
    const items = layout.shapes.map((s) => {
      const o = make(s.type, s.x ?? 0, s.y ?? 0, s.w ?? 1, s.h ?? 1, {name: s.name, r: s.r ?? 0, group, op: defaultOp('cut')});
      if (s.type === 'line') setLine(o, s.a, s.b);
      if (s.type === 'path') commitNodes(o, [{closed: true, nodes: s.pts.map((p) => ({p}))}]);
      return o;
    });
    st.division.preview = false;
    mutate(() => { st.objs.push(...items); st.sel = new Set(items.map((o) => o.id)); });
  }
  // Escala la selección (o todo) para que ocupe la superficie con un margen, sin deformarla.
  function fitToRegion(margin) {
    const list = (selected().length ? selected() : st.objs.filter((o) => !o.hidden)).filter((o) => !o.locked);
    if (!list.length) return;
    const region = regionBounds('mask'), b = selBounds(list), m = Math.max(0, margin);
    const k = Math.min((region.w - 2 * m) / b.w, (region.h - 2 * m) / b.h);
    if (!(k > 0) || !Number.isFinite(k)) { alert(uiText('El margen es demasiado grande.')); return; }
    const c0 = [b.x + b.w / 2, b.y + b.h / 2], c1 = [region.x + region.w / 2, region.y + region.h / 2];
    mutate(() => {
      for (const o of list) {
        const cx = c1[0] + k * (o.x + o.w / 2 - c0[0]), cy = c1[1] + k * (o.y + o.h / 2 - c0[1]);
        o.w *= k; o.h *= k; o.x = cx - o.w / 2; o.y = cy - o.h / 2;
        if (o.r) o.r *= k;
        if (o.cr) o.cr *= k;
        if (o.type === 'text') { o.size = clamp(o.size * k, 1, 400); measureText(o); o.x = cx - o.w / 2; o.y = cy - o.h / 2; }
      }
    });
  }
  const checkRow = (label, value, onChange) => {
    const box = h('input', {type: 'checkbox', checked: Boolean(value)});
    box.addEventListener('change', () => onChange(box.checked));
    return h('label', {class: 'ed-check'}, box, h('span', {}, label));
  };
  const block = (id, title, ...kids) => h('details', {class: 'ed-tools-block', open: st.openBlocks.has(id), ontoggle: (e) => {
    if (!e.target.isConnected) return;
    if (e.target.open) st.openBlocks.add(id); else st.openBlocks.delete(id);
    if (id === 'divide' && st.division.preview) renderUi();
  }}, h('summary', {}, title), ...kids);
  function toolsPanel() {
    const d = st.division, region = divisionRegion(), out = [];
    const refresh = () => { renderProps(); renderUi(); };
    const summary = h('p', {class: 'ed-division-summary', role: 'status'});
    const marginNote = h('p', {class: 'machine-note'}, uiText('Los cortes terminan en el margen. Para separar las piezas, usa margen 0 o corta el contorno.'));
    const extensionNote = h('p', {class: 'machine-note'}, uiText('En amarillo se ve cuánto sobresale el corte por cada borde. Comprueba que esos extremos caigan sobre una zona libre del soporte.'));
    const add = btn(uiText('Añadir cortes'), divide, uiText('Añadir los trazos al diseño'));
    const updateSummary = () => {
      const layout = divisionLayout(divisionRegion());
      summary.textContent = layout.error ??
        uiText`${layout.count} ${layout.count === 1 ? 'pieza' : 'piezas'} de ${fmt1(layout.cw)} × ${fmt1(layout.ch)} mm`;
      summary.classList.toggle('ed-division-error', Boolean(layout.error));
      add.disabled = Boolean(layout.error);
      marginNote.hidden = d.mode !== 'lines' || d.border || d.margin === 0;
      extensionField.hidden = !canExtendDivision(d);
      extensionNote.hidden = !canExtendDivision(d) || !d.extension;
    };
    const sourceSel = h('select', {'aria-label': uiText('Zona a dividir')});
    for (const [value, label] of [['auto', uiText('Automática (superficie › selección › lienzo)')], ['selected', uiText('La selección')], ['mask', uiText('La superficie reconocida')], ['manual', uiText('Medidas manuales')], ['bed', uiText('Todo el lienzo')]])
      sourceSel.append(h('option', {value, selected: d.source === value}, label));
    sourceSel.addEventListener('change', () => { d.source = sourceSel.value; refresh(); });
    const modeSel = h('select', {'aria-label': uiText('Resultado')}, h('option', {value: 'lines', selected: d.mode === 'lines'}, uiText('Cortes compartidos')), h('option', {value: 'pieces', selected: d.mode === 'pieces'}, uiText('Piezas con su propio contorno')));
    modeSel.addEventListener('change', () => { d.mode = modeSel.value; refresh(); });
    const field = (label, key, opts) => {
      const row = numberField(label, d[key], (v) => {
        d[key] = opts.max ? clamp(Math.round(v), opts.min, opts.max) : Math.max(opts.min, v);
        row.querySelector('input').value = d[key];
        updateSummary();
        renderUi();
      }, opts);
      return row;
    };
    const extensionField = field(uiText('Extender cada extremo (mm)'), 'extension', {min: 0, step: 0.5});
    updateSummary();
    out.push(block('divide', uiText('Dividir en piezas'),
      h('label', {class: 'ed-field'}, uiText('Zona'), sourceSel),
      ...(!region.error && d.source !== 'manual'
        ? [h('p', {class: 'machine-note'}, uiText`Zona: ${fmt1(region.w)} × ${fmt1(region.h)} mm (${region.label}).`)]
        : []),
      ...(d.source === 'manual' ? [
        h('div', {class: 'ed-row'}, field('X (mm)', 'x', {min: 0}), field(uiText('Y (mm)'), 'y', {min: 0})),
        h('div', {class: 'ed-row'}, field(uiText('Ancho (mm)'), 'w', {min: 1}), field(uiText('Alto (mm)'), 'h', {min: 1})),
      ] : []),
      h('div', {class: 'ed-row'}, field(uiText('Columnas'), 'cols', {step: 1, min: 1, max: 40}), field(uiText('Filas'), 'rows', {step: 1, min: 1, max: 40})),
      h('label', {class: 'ed-field'}, uiText('Resultado'), modeSel),
      field(uiText('Margen exterior (mm)'), 'margin', {min: 0}),
      ...(d.mode === 'lines' ? [checkRow(uiText('Cortar el contorno'), d.border, (v) => { d.border = v; refresh(); })]
        : [field(uiText('Hueco entre piezas (mm)'), 'gap', {min: 0})]),
      ...(d.mode === 'pieces' ? [field(uiText('Radio de esquina (mm)'), 'r', {min: 0})] : []),
      extensionField, extensionNote, summary, marginNote,
      checkRow(uiText('Mostrar vista previa'), d.preview, (v) => { d.preview = v; renderUi(); }),
      h('div', {class: 'ed-btns ed-btns-tight'}, add)));
    out.push(block('fit', uiText('Ajustar a la superficie'),
      h('p', {class: 'machine-note'}, uiText('Escala la selección (o todo el diseño) para llenar la superficie reconocida, o el lienzo si no hay máscara, sin deformarla.')),
      numberField(uiText('Margen (mm)'), d.fitMargin ?? 0, (v) => { d.fitMargin = Math.max(0, v); renderProps(); }, {min: 0}),
      h('div', {class: 'ed-btns ed-btns-tight'}, btn(uiText('Ajustar'), () => fitToRegion(d.fitMargin ?? 0), uiText('Escalar y centrar')))));
    const guideAt = h('input', {type: 'number', step: 0.5, placeholder: 'mm', 'aria-label': uiText('Posición de la guía')});
    out.push(block('rulers', uiText('Reglas y guías'),
      checkRow(uiText('Mostrar reglas (Ctrl+R)'), st.rulers, (v) => { st.rulers = v; fit(); }),
      h('p', {class: 'machine-note'}, uiText('Arrastra desde una regla para sacar una guía; arrástrala de vuelta a la regla para quitarla. Con el imán activo, todo se pega a las guías. Alt lo desactiva un momento.')),
      h('div', {class: 'ed-row'}, h('label', {class: 'ed-field'}, uiText('Guía en (mm)'), guideAt),
        h('div', {class: 'ed-btns ed-btns-tight'}, btn('Vertical', () => { const v = guideAt.valueAsNumber; if (Number.isFinite(v)) { st.guides.x.push(v); changed(); } }), btn('Horizontal', () => { const v = guideAt.valueAsNumber; if (Number.isFinite(v)) { st.guides.y.push(v); changed(); } }))),
      h('div', {class: 'ed-btns ed-btns-tight'}, btn(uiText('Guías en los bordes de la superficie'), () => {
        const r = regionBounds('mask'); st.guides.x.push(mm(r.x), mm(r.x + r.w)); st.guides.y.push(mm(r.y), mm(r.y + r.h)); changed();
      }), btn(uiText('Quitar todas las guías'), () => { st.guides = {x: [], y: []}; changed(); }, uiText('Quitar todas'), !st.guides.x.length && !st.guides.y.length))));
    return out;
  }

  function fontField(o) {
    const select = h('select', {'aria-label': uiText('Fuente')});
    const groups = window.fonts?.groups() ?? [{label: uiText('Incluida'), fonts: [['Overpass', 'Overpass']]}];
    for (const g of groups) {
      const group = h('optgroup', {label: g.label});
      for (const [value, label] of g.fonts) group.append(h('option', {value, selected: (o.font || 'Overpass') === value}, label));
      select.append(group);
    }
    if (![...select.options].some((x) => x.value === (o.font || 'Overpass'))) select.prepend(h('option', {value: o.font, selected: true}, uiText`${o.font} (no disponible)`));
    select.addEventListener('change', async () => {
      await window.fonts?.ensure(select.value);
      mutate(() => { o.font = select.value; measureText(o); });
    });
    return h('div', {class: 'ed-field'}, uiText('Fuente'), select,
      h('div', {class: 'ed-btns ed-btns-tight'},
        btn(uiText('Fuentes del sistema…'), async () => { if (await window.fonts?.loadSystem()) renderProps(); }, uiText('Leer las fuentes instaladas en este equipo')),
        btn(uiText('Subir fuente…'), async () => { const f = await window.fonts?.pickFile(); if (f) mutate(() => { o.font = f; measureText(o); }); }, uiText('Subir un archivo .ttf, .otf o .woff'))));
  }
  window.addEventListener('fonts-changed', () => {
    for (const o of st.objs) if (o.type === 'text') measureText(o);
    render();
    renderProps();
  });

  // ---------------------------------------------------------------- materiales guardados
  const PRESETS = 'm2.presets.v1';
  const presets = () => { try { return JSON.parse(localStorage.getItem(PRESETS) ?? '[]'); } catch { return []; } };
  function presetRow(ops) {
    const mode = ops[0].op.mode, all = [...(window.BUILTIN_MATERIALS ?? []).filter((p) => p.mode === mode), ...presets().filter((p) => p.mode === mode)];
    const select = h('select', {}, h('option', {value: ''}, all.length ? uiText('Material guardado…') : uiText('Sin materiales guardados')));
    all.forEach((p, i) => select.append(h('option', {value: i, title: p.note ?? ''}, uiText`${p.ref ? uiText('Referencia · ') : ''}${p.name} · ${p.power} % · ${p.speed} mm/s · ${p.passes}×`)));
    select.addEventListener('change', () => {
      const p = all[Number(select.value)];
      if (p) mutate(() => ops.forEach((o) => { Object.assign(o.op, {power: p.power, speed: p.speed, passes: p.passes}); }));
    });
    const save = btn(uiText('Guardar ajustes como material'), () => {
      const name = prompt(uiText('Nombre del material (por ejemplo, «Madera 3 mm»)'));
      if (!name || !name.trim()) return;
      const {power, speed, passes} = ops[0].op;
      const next = presets().filter((p) => !(p.name === name.trim() && p.mode === mode));
      next.push({name: name.trim().slice(0, 40), mode, power, speed, passes});
      localStorage.setItem(PRESETS, JSON.stringify(next));
      renderProps();
    });
    return h('div', {class: 'ed-presets'}, select, save);
  }

  // ---------------------------------------------------------------- capas
  function renderLayers() {
    layersList.replaceChildren(...[...st.objs].reverse().map((o) => {
      const row = h('li', {class: st.sel.has(o.id) ? 'selected' : ''});
      const name = h('button', {type: 'button', class: 'ed-layer-name', onclick: (e) => {
        if (o.locked || o.hidden) return;
        const ids = expandGroups([o.id]);
        if (e.shiftKey) for (const id of ids) st.sel.has(id) ? st.sel.delete(id) : st.sel.add(id); else st.sel = ids;
        st.tool = 'select'; renderToolbox(); changed(false);
      }}, o.name + (o.group ? uiText(' · grupo') : ''));
      name.title = uiText('Doble clic para renombrar');
      name.addEventListener('dblclick', () => { const n = prompt(uiText('Nombre del objeto'), o.name); if (n?.trim()) mutate(() => { o.name = n.trim().slice(0, 40); }); });
      const eye = h('button', {type: 'button', class: 'text-button', 'aria-pressed': String(!o.hidden), 'aria-label': `${o.hidden ? uiText('Mostrar') : uiText('Ocultar')} ${o.name}`, onclick: () => mutate(() => { o.hidden = !o.hidden; st.sel.delete(o.id); })}, o.hidden ? uiText('Oculto') : 'Visible');
      const lock = h('button', {type: 'button', class: 'text-button', 'aria-pressed': String(o.locked), 'aria-label': `${o.locked ? uiText('Desbloquear') : uiText('Bloquear')} ${o.name}`, onclick: () => mutate(() => { o.locked = !o.locked; st.sel.delete(o.id); })}, o.locked ? uiText('Bloqueado') : uiText('Libre'));
      row.append(name, eye, lock);
      return row;
    }));
    if (!st.objs.length) layersList.append(h('li', {class: 'ed-empty'}, uiText('Aún no hay objetos. Dibuja con las herramientas o importa un archivo.')));
  }

  // ---------------------------------------------------------------- teclado
  document.addEventListener('keydown', (e) => {
    if (window.currentPage !== 'editor') return;
    if (e.key === ' ' && !/INPUT|TEXTAREA|SELECT|BUTTON/.test(e.target.tagName)) { st.spaceDown = true; e.preventDefault(); }
    if (/INPUT|TEXTAREA|SELECT/.test(e.target.tagName) || e.target.isContentEditable) return;
    if (st.crop) {
      if (e.key === 'Enter') { applyCrop(); e.preventDefault(); } else if (e.key === 'Escape') { cancelCrop(); e.preventDefault(); }
      return;
    }
    const mod = e.ctrlKey || e.metaKey, k = e.key.toLowerCase();
    let used = true;
    if (mod && k === 'z') (e.shiftKey ? redo : undo)();
    else if (mod && k === 'y') redo();
    else if (mod && k === 'c') copy();
    else if (mod && k === 'x') { copy(); remove(); }
    else if (mod && k === 'v') used = false;   // lo gestiona el evento paste (imagen del portapapeles o copia interna)
    else if (mod && k === 'a') { st.sel = new Set(st.objs.filter((o) => !o.locked && !o.hidden).map((o) => o.id)); changed(false); }
    else if (mod && k === 'g') (e.shiftKey ? ungroup : group)();
    else if (mod && e.altKey && k === 'l') toggle('locked');
    else if (mod && e.altKey && k === 'h') toggle('hidden');
    else if (mod && k === 'i') $('#ed-import').click();
    else if (mod && e.shiftKey && ['l', 'r', 'e', 't', 'm'].includes(k)) alignTo({l: 'left', r: 'right', e: 'hcenter', t: 'top', m: 'vcenter'}[k]);
    else if (mod && k === 'r') { st.rulers = !st.rulers; render(); }
    else if (mod && k === ';') { const c = $('#ed-snap'); c.checked = !c.checked; render(); }
    else if (mod && (e.key === ']' || e.key === '}')) arrange(e.shiftKey ? 'front' : 'forward');
    else if (mod && (e.key === '[' || e.key === '{')) arrange(e.shiftKey ? 'back' : 'backward');
    else if (mod) used = false;
    else if (e.key === 'Escape') { if (st.pen) { st.pen = null; render(); } else if (st.tool !== 'select') setTool('select'); else { st.sel = new Set(); changed(false); } }
    else if (e.key === 'Enter' && st.pen) finishPen(false);
    else if ((e.key === 'Delete' || e.key === 'Backspace') && st.tool === 'node') deleteNode();
    else if (e.key === 'Delete' || e.key === 'Backspace') remove();
    else if (e.key.startsWith('Arrow') && st.sel.size) {
      const step = e.shiftKey ? 10 : 1, list = selected().filter((o) => !o.locked);
      mutate(() => list.forEach((o) => { if (e.key === 'ArrowLeft') o.x -= step; if (e.key === 'ArrowRight') o.x += step; if (e.key === 'ArrowUp') o.y -= step; if (e.key === 'ArrowDown') o.y += step; }));
    } else if (TOOL_KEYS[k] && !e.altKey) setTool(TOOL_KEYS[k]);
    else used = false;
    if (used) e.preventDefault();
  });
  document.addEventListener('paste', async (e) => {
    if (window.currentPage !== 'editor' || /INPUT|TEXTAREA|SELECT/.test(e.target.tagName) || e.target.isContentEditable || st.crop) return;
    const files = [...(e.clipboardData?.files ?? [])].filter((f) => f.type.startsWith('image/'));
    e.preventDefault();
    if (files.length) {
      for (const f of files) {
        const named = f.name && f.name !== 'image.png' ? f : new File([f], uiText`Imagen pegada.${f.type.split('/')[1] || 'png'}`, {type: f.type});
        await importFile(named);
      }
    } else paste();
  });
  document.addEventListener('keyup', (e) => { if (e.key === ' ') st.spaceDown = false; });

  // ---------------------------------------------------------------- exportación
  function download(name, type, data) {
    const a = h('a', {href: URL.createObjectURL(new Blob([data], {type})), download: name});
    document.body.append(a);
    a.click();
    setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 500);
  }
  const safeName = () => ($('#project-title').textContent || 'proyecto').replace(/[^\w\- áéíóúñ]/gi, '').trim() || 'proyecto';
  const textSpans = (o) => o.text.split('\n').map((line, i) => `<tspan x="0" y="${o.size * 0.92 + i * o.size * 1.2}">${line.replace(/[<>&]/g, (c) => ({'<': '&lt;', '>': '&gt;', '&': '&amp;'}[c])) || ' '}</tspan>`).join('');
  function imageMarkup(o) {
    let defs = '', filter = '';
    if (hasAdj(o)) {
      const {slope, intercept} = adjValues(o), fn = (t) => `<${t} type="linear" slope="${slope}" intercept="${intercept}"/>`;
      defs = `<defs><filter id="adj-${o.id}" color-interpolation-filters="sRGB"><feComponentTransfer>${fn('feFuncR')}${fn('feFuncG')}${fn('feFuncB')}</feComponentTransfer></filter></defs>`;
      filter = ` filter="url(#adj-${o.id})"`;
    }
    return o.crop
      ? `${defs}<svg width="${o.w}" height="${o.h}" viewBox="${o.crop.x} ${o.crop.y} ${o.crop.w} ${o.crop.h}" preserveAspectRatio="none"><image href="${o.src}" width="1" height="1" preserveAspectRatio="none"${filter}/></svg>`
      : `${defs}<image href="${o.src}" width="${o.w}" height="${o.h}" preserveAspectRatio="none"${filter}/>`;
  }
  function exportSvg() {
    const body = st.objs.filter((o) => !o.hidden).map((o) => {
      const group = `<g transform="${transformAttr(o)}">`;
      if (isVector(o)) return `${group}<path d="${pathData(localSubs(o))}" fill="none" stroke="${OP_COLOR[o.op.mode]}" stroke-width="0.1"/></g>`;
      if (o.type === 'text') return `${group}<text font-size="${o.size}" font-family="${fam(o)}"${o.bold ? ' font-weight="700"' : ''}>${textSpans(o)}</text></g>`;
      return `${group}${imageMarkup(o)}</g>`;
    }).join('\n');
    download(`${safeName()}.svg`, 'image/svg+xml', `<svg xmlns="http://www.w3.org/2000/svg" width="${BED.w}mm" height="${BED.h}mm" viewBox="0 0 ${BED.w} ${BED.h}">\n${body}\n</svg>`);
  }
  function exportImage(type) {
    const body = st.objs.filter((o) => !o.hidden).map((o) => {
      const group = `<g transform="${transformAttr(o)}">`;
      if (isVector(o)) return `${group}<path d="${pathData(localSubs(o))}" fill="none" stroke="${OP_COLOR[o.op.mode]}" stroke-width="0.4"/></g>`;
      if (o.type === 'text') return `${group}<text font-size="${o.size}" font-family="${fam(o)}"${o.bold ? ' font-weight="700"' : ''}>${textSpans(o)}</text></g>`;
      return `${group}${imageMarkup(o)}</g>`;
    }).join('');
    const dpi = clamp(Number(prompt(uiText('Resolución (50–1000 ppp)'), '300')) || 300, 50, 1000), ppm = Math.min(dpi / 25.4, 4000 / BED.w);
    const markup = `<svg xmlns="http://www.w3.org/2000/svg" width="${BED.w * ppm}" height="${BED.h * ppm}" viewBox="0 0 ${BED.w} ${BED.h}"><rect width="${BED.w}" height="${BED.h}" fill="#fff"/>${body}</svg>`;
    const img = new Image();
    img.onload = () => {
      const canvas = h('canvas', {width: Math.round(BED.w * ppm), height: Math.round(BED.h * ppm)});
      canvas.getContext('2d').drawImage(img, 0, 0);
      canvas.toBlob((blob) => download(`${safeName()}.${type === 'jpeg' ? 'jpg' : 'png'}`, blob.type, blob), `image/${type}`, 0.92);
    };
    img.onerror = () => alert(uiText('No pude generar la imagen.'));
    img.src = 'data:image/svg+xml;charset=utf-8,' + encodeURIComponent(markup);
  }
  $('#ed-export-svg').addEventListener('click', exportSvg);
  $('#ed-export-png').addEventListener('click', () => exportImage('png'));
  $('#ed-export-jpg').addEventListener('click', () => exportImage('jpeg'));
  $('#ed-undo').addEventListener('click', undo);
  $('#ed-redo').addEventListener('click', redo);

  const projectActions = $('#ed-project-actions');
  const projectSummary = projectActions.querySelector('summary');
  function closeProjectActions(restoreFocus = false) {
    projectActions.open = false;
    if (restoreFocus) projectSummary.focus();
  }
  projectActions.addEventListener('click', (e) => {
    if (e.target.closest('button')) closeProjectActions(projectActions.contains(document.activeElement));
  });
  projectActions.addEventListener('keydown', (e) => {
    if (e.key !== 'Escape' || !projectActions.open) return;
    e.preventDefault();
    e.stopPropagation();
    closeProjectActions(true);
  });
  document.addEventListener('pointerdown', (e) => {
    if (projectActions.open && !projectActions.contains(e.target)) closeProjectActions();
  });

  // ---------------------------------------------------------------- API pública
  window.editor = {
    getDoc: () => ({v: 1, objs: st.objs, photo: st.photo, mask: st.mask, goal: st.goal, tone: st.tone, defaults: st.defaults, guides: st.guides}),
    setDoc(doc) {
      st.objs = Array.isArray(doc?.objs) ? doc.objs : [];
      st.photo = typeof doc?.photo === 'string' ? doc.photo : null;
      st.mask = Array.isArray(doc?.mask) && doc.mask.length >= 3 ? doc.mask : null;
      st.goal = doc?.goal ?? null; st.tone = doc?.tone ?? null; st.defaults = doc?.defaults ?? null; st.mix = 0;
      st.guides = {x: (doc?.guides?.x ?? []).filter(Number.isFinite), y: (doc?.guides?.y ?? []).filter(Number.isFinite)};
      st.measure = null; st.nodeSel = null; st.division.preview = false;
      $('#ed-mix').value = 0;
      st.sel = new Set(); st.undo = []; st.redo = []; st.tool = 'select'; st.pen = null; st.crop = null;
      fit();
      renderToolbox();
      changed(false);
      syncBackground();
    },
    onSave(fn) { saveHook = fn; },
    insertPath(name, subs, w, hh) {
      const o = make('path', (BED.w - w) / 2, (BED.h - hh) / 2, w, hh, {name, subs});
      mutate(() => { st.objs.push(o); st.sel = new Set([o.id]); });
      st.tool = 'select';
      renderToolbox();
    },
    actions: {divide, fitToRegion, nodesFromShape, commitNodes, flattenNodes, fillet, setLine, snapPoint},
    helpers: {adjValues, hasAdj, make, fam, uid, bounds, worldSubs, isVector, isBitmap, OPS, localSubs, xf, round, measureText, importFile, st},
    refresh: () => { render(); syncBackground(); },
  };
  renderToolbox();
  changed(false);
  new ResizeObserver(([entry]) => {
    if (entry.contentRect.width && entry.contentRect.height) renderUi();
  }).observe(svg);
  window.addEventListener('section', () => {
    closeProjectActions();
    if (window.currentPage === 'editor') { render(); syncBackground(); }
  });
}
