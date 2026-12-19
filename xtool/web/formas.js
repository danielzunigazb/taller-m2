'use strict';
{
  const tau = Math.PI * 2;
  const circle = (cx, cy, r, n = 72) => Array.from({length: n}, (_, i) => [cx + r * Math.cos(i / n * tau), cy + r * Math.sin(i / n * tau)]);
  const rrect = (x, y, w, h, r, n = 8) => {
    const out = [], c = [[x + w - r, y + r, -90], [x + w - r, y + h - r, 0], [x + r, y + h - r, 90], [x + r, y + r, 180]];
    for (const [cx, cy, a0] of c) for (let i = 0; i <= n; i++) { const a = (a0 + 90 * i / n) * Math.PI / 180; out.push([cx + r * Math.cos(a), cy + r * Math.sin(a)]); }
    return out;
  };
  const polar = (n, f) => Array.from({length: n}, (_, i) => { const t = i / n * tau, r = f(t); return [r * Math.cos(t - Math.PI / 2), r * Math.sin(t - Math.PI / 2)]; });
  const closed = (pts) => ({closed: true, pts});

  // Cada forma devuelve subtrazos en unidades arbitrarias; se normalizan al insertar.
  const SHAPES = [
    [uiText('Corazón'), () => [closed(Array.from({length: 120}, (_, i) => { const t = i / 120 * tau; return [16 * Math.sin(t) ** 3, -(13 * Math.cos(t) - 5 * Math.cos(2 * t) - 2 * Math.cos(3 * t) - Math.cos(4 * t))]; }))]],
    [uiText('Flecha'), () => [closed([[0, 30], [60, 30], [60, 10], [100, 50], [60, 90], [60, 70], [0, 70]])]],
    [uiText('Cruz'), () => [closed([[35, 0], [65, 0], [65, 35], [100, 35], [100, 65], [65, 65], [65, 100], [35, 100], [35, 65], [0, 65], [0, 35], [35, 35]])]],
    [uiText('Luna'), () => {
      // Círculo exterior (R=50) menos otro desplazado (r=40, d=15): intersecciones calculadas.
      const R = 50, r = 40, d = 15, dx = (d * d + R * R - r * r) / (2 * d), dy = Math.sqrt(R * R - dx * dx);
      const a1 = Math.atan2(dy, dx), b1 = Math.atan2(dy, dx - d), pts = [];
      for (let i = 0; i <= 80; i++) { const a = a1 + (2 * Math.PI - 2 * a1) * i / 80; pts.push([50 + R * Math.cos(a), 50 + R * Math.sin(a)]); }
      for (let i = 0; i <= 80; i++) { const a = (2 * Math.PI - b1) - (2 * Math.PI - 2 * b1) * i / 80; pts.push([50 + d + r * Math.cos(a), 50 + r * Math.sin(a)]); }
      return [closed(pts)];
    }],
    [uiText('Gota'), () => [closed(Array.from({length: 100}, (_, i) => { const t = i / 100 * tau; return [Math.sin(t) * Math.sin(t / 2) ** 1.2 * 50, -Math.cos(t) * 50]; }))]],
    [uiText('Flor'), () => [closed(polar(180, (t) => 60 + 40 * Math.cos(6 * t)))]],
    [uiText('Engranaje'), () => {
      const teeth = 12, pts = [];
      for (let i = 0; i < teeth; i++) for (const [d, r] of [[-0.28, 42], [-0.14, 50], [0.14, 50], [0.28, 42]]) { const a = (i + 0.5 + d) / teeth * tau - Math.PI / 2; pts.push([50 + r * Math.cos(a), 50 + r * Math.sin(a)]); }
      return [closed(pts), closed(circle(50, 50, 14))];
    }],
    [uiText('Rayo'), () => [closed([[60, 0], [15, 55], [45, 55], [30, 100], [85, 40], [55, 40]])]],
    [uiText('Casa'), () => [closed([[0, 45], [50, 0], [100, 45], [85, 45], [85, 100], [15, 100], [15, 45]])]],
    [uiText('Marca de verificación'), () => [closed([[0, 55], [14, 41], [38, 65], [86, 12], [100, 26], [38, 94]])]],
    [uiText('Burbuja de diálogo'), () => { const r = rrect(0, 0, 100, 65, 14); return [closed([...r.slice(0, 18), [75, 65], [26, 92], [46, 65], ...r.slice(18)])]; }],
    [uiText('Anillo'), () => [closed(circle(50, 50, 50)), closed(circle(50, 50, 34))]],
    [uiText('Semicírculo'), () => [closed(Array.from({length: 61}, (_, i) => [50 + 50 * Math.cos(Math.PI + Math.PI * i / 60), 50 + 50 * Math.sin(Math.PI + Math.PI * i / 60)]))]],
    [uiText('Trapecio'), () => [closed([[20, 0], [80, 0], [100, 60], [0, 60]])]],
    [uiText('Placa con agujeros'), () => [closed(rrect(0, 0, 100, 60, 8)), closed(circle(10, 30, 3.5, 24)), closed(circle(90, 30, 3.5, 24))]],
    [uiText('Llavero redondo'), () => [closed(circle(50, 55, 50)), closed(circle(50, 10, 4.5, 24))]],
  ];

  function normalize(subs) {
    const xs = subs.flatMap((s) => s.pts.map((p) => p[0])), ys = subs.flatMap((s) => s.pts.map((p) => p[1]));
    const x0 = Math.min(...xs), y0 = Math.min(...ys), w = Math.max(Math.max(...xs) - x0, 0.001), h = Math.max(Math.max(...ys) - y0, 0.001);
    return {aspect: h / w, subs: subs.map((s) => ({closed: s.closed, pts: s.pts.map(([x, y]) => [(x - x0) / w, (y - y0) / h])}))};
  }
  const preview = (subs) => {
    const n = normalize(subs), d = n.subs.map((s) => 'M' + s.pts.map((p) => `${(p[0] * 40).toFixed(1)} ${(p[1] * 40 * n.aspect).toFixed(1)}`).join('L') + 'Z').join('');
    return `<svg viewBox="-2 -2 44 ${40 * n.aspect + 4}" aria-hidden="true"><path d="${d}" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linejoin="round"/></svg>`;
  };

  // ---------------------------------------------------------------- biblioteca de formas
  const dialog = $('#ed-shapes'), grid = $('#shape-grid');
  grid.replaceChildren(...SHAPES.map(([name, make]) => {
    const item = document.createElement('li');
    const button = document.createElement('button');
    button.type = 'button';
    button.className = 'shape-item';
    button.innerHTML = preview(make());
    const label = document.createElement('span');
    label.textContent = name;
    button.append(label);
    button.addEventListener('click', () => {
      const n = normalize(make()), w = 40;
      window.editor.insertPath(name, n.subs, w, w * n.aspect);
      dialog.close();
    });
    item.append(button);
    return item;
  }));
  window.openShapes = () => dialog.showModal();
  $('#shapes-close').addEventListener('click', () => dialog.close());

  // ---------------------------------------------------------------- materiales de referencia (solo lo medido en esta M2)
  window.BUILTIN_MATERIALS = [
    {ref: true, name: uiText('Cartón kraft'), mode: 'cut', power: 100, speed: 5, passes: 2, note: uiText('Ajuste probado en esta M2.')},
    {ref: true, name: uiText('Madera 3 mm'), mode: 'cut', power: 100, speed: 5, passes: 3, note: uiText('Corte probado en esta M2 con la madera suministrada.')},
    {ref: true, name: uiText('Madera 3 mm'), mode: 'engrave', power: 30, speed: 40, passes: 1, note: uiText('Grabado probado en esta M2.')},
    {ref: true, name: uiText('Papel (hoja suelta)'), mode: 'cut', power: 55, speed: 35, passes: 1, note: uiText('Abrió la hoja en una prueba; 25 % a 50 mm/s solo la marcó. Haz una prueba corta antes.')},
  ];

  // ---------------------------------------------------------------- plantillas de proyecto
  const CX = 216, CY = 169.5;
  function pathObject(name, polys, op, dx = 0, dy = 0, extraName) {
    const subs = polys.map((p) => ({closed: true, pts: p}));
    const n = normalize(subs);
    const xs = subs.flatMap((s) => s.pts.map((p) => p[0])), ys = subs.flatMap((s) => s.pts.map((p) => p[1]));
    const w = Math.max(...xs) - Math.min(...xs), h = Math.max(...ys) - Math.min(...ys);
    const o = window.editor.helpers.make('path', CX + dx - w / 2, CY + dy - h / 2, w, h, {name: extraName ?? name, subs: n.subs});
    o.op = op;
    return o;
  }
  const textObject = (text, size, dx, dy, bold = false) => {
    const o = window.editor.helpers.make('text', 0, 0, 10, 10, {text, size, bold, spacing: 0, font: 'Overpass', name: uiText`Texto «${text.split('\n')[0]}»`});
    window.editor.helpers.measureText(o);
    o.x = CX + dx - o.w / 2;
    o.y = CY + dy - o.h / 2;
    return o;
  };
  const cut = (power = 100, speed = 10, passes = 1) => ({mode: 'cut', power, speed, passes});
  const engrave = (power = 20, speed = 40, passes = 1) => ({mode: 'engrave', power, speed, passes});

  window.TEMPLATES = [
    {name: uiText('Llavero circular'), desc: uiText('Disco de 38,5 mm con agujero de 3,5 mm y nombre grabado.'), build: () => [
      pathObject(uiText('Contorno y agujero'), [circle(0, 0, 19.25, 96), circle(0, -14.5, 1.75, 24)], cut(), 0, 0, uiText('Contorno y agujero')),
      textObject(uiText('Nombre'), 6, 0, 3, true)]},
    {name: uiText('Etiqueta con agujero'), desc: uiText('Rectángulo redondeado de 80 × 30 mm con agujero y dos líneas de texto.'), build: () => [
      pathObject(uiText('Contorno y agujero'), [rrect(-40, -15, 80, 30, 5), circle(-34, 0, 2, 24)], cut(), 0, 0, uiText('Contorno y agujero')),
      textObject(uiText('Texto\nsecundario'), 6, 3, 0)]},
    {name: uiText('Posavasos'), desc: uiText('Disco de 90 mm con un anillo grabado de 80 mm.'), build: () => [
      pathObject(uiText('Contorno'), [circle(0, 0, 45, 120)], cut(), 0, 0),
      pathObject(uiText('Anillo grabado'), [circle(0, 0, 40, 120)], engrave(), 0, 0)]},
    {name: uiText('Tarjeta de texto'), desc: uiText('Tarjeta de 85 × 55 mm con título grabado.'), build: () => [
      pathObject(uiText('Contorno'), [rrect(-42.5, -27.5, 85, 55, 3)], cut(), 0, 0),
      textObject(uiText('Tu texto aquí'), 8, 0, 0, true)]},
    {name: uiText('Prueba de corte en línea'), desc: uiText('Línea de 20 mm para probar potencia y rapidez sobre un sobrante.'), build: () => {
      const o = pathObject(uiText('Línea de prueba'), [[[-10, 0], [10, 0]]], cut(), 0, 0);
      o.subs[0].closed = false;
      return [o];
    }},
  ];
}
