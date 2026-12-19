'use strict';

const editorDivision = (() => {
  const {clamp, lerp} = editorGeometry;

  // El borrador y los objetos definitivos comparten las mismas coordenadas en mm.
  const canExtendDivision = (d) => d.mode === 'lines' && !d.border && d.margin === 0;

  function divisionLayout(src, d, bed) {
    if (src.error) return {error: src.error};
    const m = Math.max(0, d.margin), separate = d.mode === 'pieces';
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
      const inBed = ([x, y]) => x >= 0 && x <= bed.w && y >= 0 && y <= bed.h;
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
  return {canExtendDivision, divisionLayout};
})();
