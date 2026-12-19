'use strict';
{
  const ed = () => window.editor;
  const select = $('#design-phase');
  const fileInput = $('#design-file');
  const ORDER = {engrave: 0, color: 1, cut: 2};   // grabar primero, cortar al final para que la pieza no se suelte
  let phases = [];
  let loadRevision = 0;
  const fileChanged = () => fileInput.dispatchEvent(new Event('change', {bubbles: true}));

  function vectorSvg(objs) {
    const subs = objs.flatMap((o) => ed().helpers.worldSubs(o));
    const xs = subs.flatMap((s) => s.pts.map((p) => p[0])), ys = subs.flatMap((s) => s.pts.map((p) => p[1]));
    const x0 = Math.min(...xs), y0 = Math.min(...ys), w = Math.max(...xs) - x0, h = Math.max(...ys) - y0;
    const d = subs.map((s) => 'M' + s.pts.map((p) => `${(p[0] - x0).toFixed(3)} ${(p[1] - y0).toFixed(3)}`).join('L') + (s.closed ? 'Z' : '')).join('');
    return {x0, y0, w, h, text: `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${Math.max(w, 0.01).toFixed(3)} ${Math.max(h, 0.01).toFixed(3)}"><path d="${d}" fill="none" stroke="black"/></svg>`};
  }

  function computePhases() {
    const {st, isVector, isBitmap, bounds, OPS} = ed().helpers;
    const visible = st.objs.filter((o) => !o.hidden);
    const out = [];
    const groups = new Map();
    for (const o of visible.filter(isVector)) {
      const key = [o.op.mode, o.op.power, o.op.speed, o.op.passes].join('|');
      if (!groups.has(key)) groups.set(key, []);
      groups.get(key).push(o);
    }
    for (const list of groups.values()) {
      const op = list[0].op, box = vectorSvg(list);
      out.push({kind: 'svg', op, objs: list, label: uiText`${OPS[op.mode]} de trazos · ${op.power} % · ${op.speed} mm/s · ${op.passes}× · ${list.length} ${uiText(list.length === 1 ? 'objeto' : 'objetos')}`,
        center: [box.x0 + box.w / 2, box.y0 + box.h / 2], width: Math.max(box.w, 0.5), svg: box.text});
    }
    for (const o of visible.filter(isBitmap)) {
      const b = bounds(o);
      out.push({kind: 'image', op: o.op, objs: [o], center: [b.x + b.w / 2, b.y + b.h / 2], width: b.w,
        label: uiText`${OPS[o.op.mode]} de imagen · ${o.name}${o.op.mode === 'color' ? '' : uiText` · ${o.op.power} % · ${o.op.speed} mm/s`}`});
    }
    return out.sort((a, b) => ORDER[a.op.mode] - ORDER[b.op.mode]);
  }

  async function bitmapFile(phase) {
    const {bounds} = ed().helpers, o = phase.objs[0], b = bounds(o);
    const ppm = Math.min(10, 4000 / Math.max(b.w, b.h));
    const canvas = document.createElement('canvas');
    canvas.width = Math.max(2, Math.round(b.w * ppm));
    canvas.height = Math.max(2, Math.round(b.h * ppm));
    const ctx = canvas.getContext('2d');
    if (o.op.mode !== 'color') { ctx.fillStyle = '#fff'; ctx.fillRect(0, 0, canvas.width, canvas.height); }
    ctx.scale(ppm, ppm);
    ctx.translate(-b.x, -b.y);
    const mask = ed().helpers.st.mask;
    if (o.type === 'image' && o.clipMask && mask) {   // lo que sale de la máscara no se graba
      ctx.beginPath();
      mask.forEach(([mx, my], i) => (i ? ctx.lineTo(mx, my) : ctx.moveTo(mx, my)));
      ctx.closePath();
      ctx.clip();
    }
    ctx.translate(o.x + o.w / 2, o.y + o.h / 2);
    ctx.rotate((o.rot || 0) * Math.PI / 180);
    ctx.scale(o.fx ? -1 : 1, o.fy ? -1 : 1);
    ctx.translate(-o.w / 2, -o.h / 2);
    if (o.type === 'image') {
      const img = await new Promise((resolve, reject) => { const i = new Image(); i.onload = () => resolve(i); i.onerror = reject; i.src = o.src; });
      const c = o.crop ?? {x: 0, y: 0, w: 1, h: 1};
      const sw = Math.max(1, Math.round(c.w * img.naturalWidth)), sh = Math.max(1, Math.round(c.h * img.naturalHeight));
      const tmp = document.createElement('canvas');
      tmp.width = sw; tmp.height = sh;
      const tctx = tmp.getContext('2d', {willReadFrequently: true});
      tctx.drawImage(img, c.x * img.naturalWidth, c.y * img.naturalHeight, c.w * img.naturalWidth, c.h * img.naturalHeight, 0, 0, sw, sh);
      if (ed().helpers.hasAdj(o)) {   // brillo, contraste e invertir: misma fórmula que la vista del editor
        const {slope, intercept} = ed().helpers.adjValues(o);
        const data = tctx.getImageData(0, 0, sw, sh), px = data.data;
        for (let i = 0; i < px.length; i += 4)
          for (let k = 0; k < 3; k++) px[i + k] = Math.max(0, Math.min(255, Math.round((slope * (px[i + k] / 255) + intercept) * 255)));
        tctx.putImageData(data, 0, 0);
      }
      ctx.drawImage(tmp, 0, 0, o.w, o.h);
    } else {
      const family = ed().helpers.fam(o);
      await document.fonts.load(`${o.bold ? 700 : 400} 20px ${family}`);
      ctx.fillStyle = '#000';
      ctx.font = `${o.bold ? 700 : 400} ${o.size}px ${family}`;
      ctx.letterSpacing = `${o.spacing || 0}px`;
      o.text.split('\n').forEach((line, i) => ctx.fillText(line, 0, o.size * 0.92 + i * o.size * 1.2));
    }
    const blob = await new Promise((resolve) => canvas.toBlob(resolve, 'image/png'));
    if (!blob) throw new Error('PNG');
    return new File([blob], 'trabajo.png', {type: 'image/png'});
  }

  async function load(index) {
    const revision = ++loadRevision;
    const phase = phases[index];
    fileInput.value = '';
    fileChanged();
    if (!phase) return;
    const stillSelected = () => revision === loadRevision && select.value === String(index) &&
      window.currentPage === 'diseno' && !window.laserController?.busy();
    try {
      const file = phase.kind === 'svg' ? new File([phase.svg], 'trabajo.svg', {type: 'image/svg+xml'}) : await bitmapFile(phase);
      if (!stillSelected()) return;
      const transfer = new DataTransfer();
      transfer.items.add(file);
      fileInput.files = transfer.files;
    } catch {
      if (stillSelected()) window.reportDesignPhaseError();
      return;
    }
    const set = (name, value) => { $(`#design-${name}`).value = value; };
    set('operation', phase.op.mode);
    if (phase.op.mode !== 'color') { set('power', phase.op.power); set('speed', phase.op.speed); set('passes', phase.op.passes); }
    set('x', phase.center[0].toFixed(2));
    set('y', phase.center[1].toFixed(2));
    set('width', phase.width.toFixed(2));
    set('rotation', 0);
    if (phase.kind === 'image') { set('method', 'dither'); set('pitch', 0.25); }
    fileChanged();
    $('#design-operation').dispatchEvent(new Event('input', {bubbles: true}));
    $('#design-x').dispatchEvent(new Event('input', {bubbles: true}));
  }

  function fill() {
    phases = computePhases();
    const previous = select.value;
    select.replaceChildren(...(phases.length
      ? phases.map((p, i) => Object.assign(document.createElement('option'), {value: String(i), textContent: `${i + 1}. ${p.label}`}))
      : [Object.assign(document.createElement('option'), {value: '', textContent: uiText('Sin objetos: vuelve al editor')})]));
    if (previous && phases[Number(previous)]) select.value = previous;
  }

  select.addEventListener('change', () => { if (select.value !== '' && !window.laserController?.busy()) load(Number(select.value)); });
  window.addEventListener('section', () => {
    if (window.currentPage !== 'diseno' || window.laserController?.busy()) return;
    fill();
    load(phases.length ? Number(select.value || 0) : -1);
  });
  $('#ed-process').addEventListener('click', () => {
    if (!window.laserController?.busy()) select.selectedIndex = 0;
    location.hash = '#diseno';
  });
  window.computePhases = computePhases;
}
