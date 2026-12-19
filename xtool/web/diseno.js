'use strict';
{
  const form = $('#design-form');
  const photo = $('#design-photo');
  const preview = $('#design-preview');
  const file = $('#design-file');
  const build = $('#design-build');
  const review = $('#design-review');
  const capture = $('#design-photo-button');
  const info = $('#design-notice');
  const bed = $('#design-bed');
  const center = $('#design-center');
  const present = $('#design-present');
  const prepare = $('#design-prepare');
  const liveButton = $('#design-live');
  const visual = $('#design-visual');
  const fitSection = $('#design-fit');
  const fitButton = $('#design-fit-button');
  const fitReference = $('#design-reference');
  const fitNote = $('#design-fit-note');
  const lastButton = $('#design-last-button');
  let liveSeen = false;
  const live = window.createLive({
    canvas: $('#design-live-frame'),
    camera: () => 'far',
    rectify: () => true,
    message: (text, tone = '') => report(text, tone === 'alert' ? 'error' : ''),
    onState: (open, stopping) => {
      liveButton.setAttribute('aria-pressed', String(open));
      liveButton.disabled = stopping;
      liveButton.querySelector('span').textContent = stopping ? uiText('Cerrando vídeo…') : open ? uiText('Cerrar vídeo') : uiText('Ver en vivo con mi diseño');
      render();
    },
    onFrame: () => { if (planId && !preview.hidden && !liveSeen) { liveSeen = true; render(); } },
  });
  window.designLive = live;
  const field = (name) => $(`#design-${name}`);
  const inputs = [...form.querySelectorAll('input, select')];
  let captureId = '';
  let duration = null;
  let planId = '';
  let planInstance = '';
  let designRevision = 0;
  window.currentDesignPlan = (instance = '') => instance === planInstance ? planId : '';
  let checked = false;
  let busy = false;
  let replacePlacement = false;
  let colorSize = null, colorReady = false, colorReading = false, prepared = false, inkHelper = true;
  let colorInspection = 0;
  let fitNoteTouched = false;
  const format = new Intl.NumberFormat(uiLanguage);
  const millimeters = new Intl.NumberFormat(uiLanguage, {maximumFractionDigits: 1});
  const laserControls = [...form.querySelectorAll('.laser-parameter')];
  const isColor = () => field('operation').value === 'color';

  function report(message, tone = '') {
    info.hidden = !message;
    info.textContent = message;
    info.dataset.tone = tone;
  }
  window.reportDesignPhaseError = () => report(uiText('No pude preparar esta fase. Revisa la imagen o la fuente en el editor.'), 'error');

  function selectedFormat() {
    const name = file.files[0]?.name ?? '';
    if (/\.svg$/i.test(name)) return 'svg';
    if (/\.(?:png|jpe?g)$/i.test(name)) return 'image';
    return '';
  }

  function replaceImage(image, next) {
    if (image.src.startsWith('blob:')) URL.revokeObjectURL(image.src);
    image.hidden = !next;
    if (next) image.src = next;
    else image.removeAttribute('src');
  }

  function render() {
    const type = selectedFormat();
    const cut = type === 'svg' && field('operation').value === 'cut';
    const raster = type === 'image';
    const color = isColor();
    const laserActive = Boolean(window.laserController?.active());
    const locked = busy || laserActive;
    inputs.forEach((input) => { input.disabled = locked; });
    field('operation').querySelector('[value=cut]').disabled = raster;
    field('operation').querySelector('[value=color]').disabled = type === 'svg';
    field('rotation-field').hidden = raster && !color;
    field('rotation').disabled = locked || (raster && !color);
    field('bitmap').hidden = !raster || color;
    field('bitmap').querySelectorAll('input, select').forEach((input) => { input.disabled = locked || !raster || color; });
    field('threshold-field').hidden = field('method').value !== 'threshold';
    for (const label of laserControls) {
      label.hidden = color;
      label.querySelector('input').disabled = locked || color;
    }
    field('color').hidden = !color;
    updateFitHint();
    fitButton.disabled = locked || !color || !raster || !captureId;
    lastButton.disabled = locked || !color || !raster;
    field('intro').textContent = color ? uiText('Coloca la imagen sobre la pieza y comprueba el módulo de tinta.')
      : uiText('Coloca un dibujo sobre la pieza y comprueba el recorrido del láser.');
    field('view-title').textContent = color ? uiText('Color en la mesa') : uiText('Trazado en la mesa');
    field('color-refresh').disabled = colorReading || locked;
    field('power').max = cut ? '100' : '60';
    field('speed').min = cut ? '3' : '8';
    field('width').max = color ? '406' : '432';
    capture.disabled = locked;
    build.disabled = locked || !type || replacePlacement;
    build.querySelector('span').textContent = color ? uiText('Vista previa de color') : uiText('Calcular trazado');
    review.hidden = !captureId || !planId || laserActive;
    review.disabled = locked;
    $('#design-stage').hidden = !checked || laserActive;
    prepare.textContent = color ? uiText('Medir y preparar la impresión') : uiText('Medir y preparar');
    $('#design-present-text').textContent = color
      ? uiText('Estoy frente a la M2, la tapa está cerrada, la tapa del cartucho está retirada y la pieza está plana bajo el centro de la imagen.')
      : uiText('Estoy frente a la M2, la tapa está cerrada y la mira cae sobre una zona plana de la pieza.');
    const draft = $('#design-draft');
    draft.hidden = !color;
    draft.disabled = locked || !liveSeen || !visual.checked || !colorReady || colorReading || prepared;
    visual.disabled = locked || !liveSeen;
    liveButton.disabled = (liveButton.disabled && live.active) || (busy && !live.active);
    prepare.disabled = locked || !checked || !liveSeen || !visual.checked || !present.checked ||
      (color && (!colorReady || colorReading || !inkHelper));
    field('color-downloads').hidden = !color || !prepared;
    // Qué falta para habilitar «Medir y preparar»: así el botón apagado nunca es un misterio.
    const missing = [];
    if (!liveSeen) missing.push(uiText('Pulsa «Ver en vivo con mi diseño» y espera a que aparezca la imagen de la cámara.'));
    else if (!visual.checked) missing.push(uiText('Marca «Lo comparé yo con el vídeo en vivo y el diseño coincide con mi pieza».'));
    if (!present.checked) missing.push(uiText('Marca que estás frente a la M2.'));
    if (color && colorReading) missing.push(uiText('Consultando el módulo de color…'));
    else if (color && !colorReady) missing.push(uiText`El módulo de color no está listo: ${field('color-status').textContent}`);
    if (color && !inkHelper) missing.push(uiText('Falta el generador de datos de tinta en este equipo.'));
    const why = $('#design-prepare-why');
    why.replaceChildren(...missing.map((text) => Object.assign(document.createElement('li'), {textContent: text})));
    why.hidden = !missing.length || laserActive || !checked;
    bed.toggleAttribute('data-place', Boolean(type) && !locked);
    $('#design-empty').hidden = Boolean(type || captureId);
    const x = field('x').valueAsNumber;
    const y = field('y').valueAsNumber;
    center.hidden = !type || !Number.isFinite(x) || !Number.isFinite(y) || (color && Boolean(planId));
    center.style.left = `${x / 432 * 100}%`;
    center.style.top = `${y / 339 * 100}%`;
    $('#design-footnote').textContent = color
      ? colorSize ? uiText`${millimeters.format(colorSize[2])} × ${millimeters.format(colorSize[3])} mm. Los colores en pantalla son orientativos.`
        : uiText('La preparación guarda un borrador local. Aquí todavía no se imprime.')
      : duration === null
      ? uiText('Los valores iniciales sirven para simular. Confirma los ajustes del material.')
      : uiText`Tiempo estimado: ${format.format(duration)} s.`;
  }

  // Solo se ajusta con una foto vigente y una imagen nueva elegida; el texto dice qué falta (salvo tras un ajuste).
  function updateFitHint() {
    if (!fitNoteTouched) {
      fitNote.dataset.tone = '';
      fitNote.textContent = !isColor() ? uiText('Elige la operación «Imprimir a color» para ajustar la imagen a una capa ya impresa.')
        : !captureId ? uiText('Toma una foto de la mesa con la capa ya impresa a la vista.')
        : !selectedFormat() ? uiText('Elige la imagen nueva.')
        : uiText('Con la capa impresa en la foto, pulsa Ajustar. Si añades el archivo de esa capa, el ajuste es más preciso.');
    }
  }

  function confidenceLabel(value) { return uiText(value >= 0.7 ? 'alta' : value >= 0.35 ? 'media' : 'baja'); }

  async function fitToPrint() {
    const image = file.files[0], reference = fitReference.files[0];
    if (!image || busy || !captureId || selectedFormat() !== 'image') return;
    if (image.size + (reference?.size ?? 0) > 8 * 1024 * 1024) {
      fitNoteTouched = true;
      fitNote.dataset.tone = 'alert';
      fitNote.textContent = uiText('Las dos imágenes no pueden superar 8 MB entre las dos.');
      return;
    }
    const revision = designRevision;
    await live.stop();
    if (revision !== designRevision || busy) return;
    busy = true;
    fitNoteTouched = true;
    fitNote.dataset.tone = '';
    fitNote.textContent = uiText('Buscando lo impreso en la foto… puede tardar unos segundos.');
    render();
    let fit = null;
    try {
      const response = await fetch('/api/color/fit', {
        method: 'POST',
        headers: {'X-Mesa': 'color', 'X-Mesa-Captura': captureId, 'X-Mesa-Ref-Length': String(reference?.size ?? 0)},
        body: new Blob(reference ? [reference, image] : [image]),
      });
      if (!response.ok) throw new Error(uiText(await response.text()));
      fit = await response.json();
    } catch (error) {
      if (revision === designRevision) {
        fitNote.dataset.tone = 'alert';
        fitNote.textContent = error instanceof TypeError ? uiText('No pude conectar con Taller M2.') : error.message;
      }
    }
    busy = false;
    if (!fit || revision !== designRevision) { render(); return; }
    field('x').value = fit.x.toFixed(1);
    field('y').value = fit.y.toFixed(1);
    field('width').value = fit.width.toFixed(1);
    field('rotation').value = fit.angle.toFixed(1);
    replacePlacement = false;
    const low = fit.confidence < 0.35;
    fitNote.dataset.tone = low ? 'alert' : 'done';
    fitNote.textContent = uiText`${fit.mode === 'referencia' ? uiText('Capa encontrada') : uiText('Ajuste por rectángulo')} · confianza ${confidenceLabel(fit.confidence)} (${Math.round(fit.confidence * 100)} %). ${uiText(fit.note)}` +
      (low ? uiText(' Revisa la posición sobre la foto o corrige los valores a mano.') : uiText(' Revísalo sobre la foto antes de preparar.'));
    render();
    form.requestSubmit();
  }

  // La capa anterior se imprimió en coordenadas de la máquina: repetirlas pone la nueva exactamente encima sin pasar por
  // la escala de la foto (que en el centro de la mesa muestra las cosas ~7 % más pequeñas). Solo vale si la pieza no se movió.
  async function useLastPlacement() {
    if (!file.files[0] || busy || selectedFormat() !== 'image') return;
    const revision = designRevision;
    busy = true;
    fitNoteTouched = true;
    fitNote.dataset.tone = '';
    fitNote.textContent = uiText('Leyendo la posición de la última capa impresa…');
    render();
    let last = null;
    try {
      const response = await fetch('/api/color/last');
      if (!response.ok) throw new Error(uiText(await response.text()));
      last = await response.json();
    } catch (error) {
      if (revision === designRevision) {
        fitNote.dataset.tone = 'alert';
        fitNote.textContent = error instanceof TypeError ? uiText('No pude conectar con Taller M2.') : error.message;
      }
    }
    busy = false;
    if (!last || revision !== designRevision) { render(); return; }
    field('x').value = last.x.toFixed(2);
    field('y').value = last.y.toFixed(2);
    field('width').value = last.width.toFixed(2);
    field('rotation').value = last.angle.toFixed(2);
    replacePlacement = false;
    const minutes = Math.round(last.age / 60);
    fitNote.dataset.tone = 'done';
    fitNote.textContent = uiText`Misma posición, tamaño y giro de la última capa impresa (hace ${minutes < 1 ? uiText('menos de 1') : minutes} min). ` +
      uiText('Vale solo si la hoja no se ha movido desde entonces; compruébalo sobre la foto.');
    render();
    form.requestSubmit();
  }

  function invalidate() {
    designRevision++;
    duration = null;
    planId = '';
    planInstance = '';
    window.jobPlan = null;
    liveSeen = false;
    visual.checked = false;
    checked = false;
    colorSize = null;
    prepared = false;
    present.checked = false;
    preview.classList.remove('color-preview');
    replaceImage(preview, null);
  }

  async function takePhoto(check) {
    const revision = designRevision;
    await live.stop();
    if (busy || (check && revision !== designRevision)) return;
    busy = true;
    report(check ? uiText('Tomando otra foto para comprobar la posición…') : uiText('Tomando una foto de la mesa…'));
    render();
    try {
      const response = await fetch(check ? '/api/review' : '/api/capture', {
        method: 'POST', headers: {'X-Mesa': 'foto', 'X-Mesa-Captura': captureId,
          'X-Mesa-Plan': check ? planId : '', 'X-Mesa-Instance': check ? planInstance : ''},
      });
      if (check && revision !== designRevision) return;
      if (!response.ok) {
        if (response.status === 409) {
          captureId = '';
          delete photo.dataset.capture;
          replacePlacement = true;
          invalidate();
          replaceImage(photo, null);
          field('photo-label').textContent = uiText('Mesa virtual · 432 × 339 mm');
        }
        throw new Error(uiText(await response.text()));
      }
      const image = await response.blob();
      if (check && revision !== designRevision) return;
      captureId = response.headers.get('X-Mesa-Captura');
      photo.dataset.capture = captureId ?? '';
      replaceImage(photo, URL.createObjectURL(image));
      field('photo-label').textContent = check ? uiText('Foto de revisión') : uiText('Foto de la cámara superior');
      if (check && response.headers.get('X-Mesa-Material') === 'cambio') {
        invalidate();
        replacePlacement = true;
        report(uiText('La mesa cambió. Coloca de nuevo el centro y calcula otro trazado.'), 'error');
      } else if (check) {
        checked = true;
        present.checked = false;
        report(isColor() ? uiText('Comprueba que toda la imagen queda dentro de la pieza en la foto nueva.')
          : uiText('Compara las líneas con la pieza en la foto nueva. Confirma su posición antes de medir.'), 'done');
      } else {
        fitNoteTouched = false;
        invalidate();
        replacePlacement = Boolean(selectedFormat());
        report(replacePlacement ? uiText('Indica el centro del dibujo sobre esta foto.') : '');
      }
    } catch (error) {
      report(error instanceof TypeError ? uiText('No pude conectar con Taller M2.') : error.message, 'error');
    } finally {
      busy = false;
      render();
    }
  }

  async function refreshColor() {
    if (!isColor()) return;
    const inspection = ++colorInspection;
    colorReady = false;
    colorReading = true;
    field('color-status').textContent = uiText('Consultando el módulo de color…');
    render();
    try {
      const response = await fetch('/api/machine');
      if (!response.ok) throw new Error(uiText(await response.text()));
      const state = await response.json();
      if (inspection !== colorInspection) return;
      let note;
      if (state.head?.type !== 'PRINT' || state.head?.manufacture !== 'HANYIN')
        note = uiText('No se detectó el módulo de color HANYIN. Puedes preparar la vista previa.');
      else if (state.cartridge?.status !== true) note = uiText('Instala el cartucho y comprueba que la M2 lo detecta.');
      else if (state.cap?.status !== true) note = uiText('Retira la tapa del cartucho y actualiza el estado.');
      else if (['C','M','Y','K'].some((channel) => !Number.isFinite(state.ink?.[channel]) || state.ink[channel] < 3 || state.ink[channel] > 100))
        note = uiText('Falta confirmar tinta suficiente en los cuatro canales.');
      else if (state.lid?.state !== false || state.job?.state !== 'Idle' ||
               state.job?.homing_status !== false || state.job?.motion_status !== false)
        note = uiText('La M2 debe estar en reposo y con la tapa cerrada.');
      else {
        colorReady = true;
        note = uiText('Módulo y cartucho detectados. La preparación volverá a comprobarlos.');
      }
      field('color-status').textContent = note;
    } catch {
      if (inspection === colorInspection) field('color-status').textContent = uiText('No pude consultar el módulo. Puedes calcular la vista previa sin conexión.');
    } finally {
      if (inspection === colorInspection) {
        colorReading = false;
        render();
      }
    }
  }

  async function calculate(event) {
    event.preventDefault();
    const type = selectedFormat();
    if (!type || busy || replacePlacement || !form.reportValidity()) return;
    const source = file.files[0];
    if (source.size > (type === 'svg' ? 512 * 1024 : 8 * 1024 * 1024)) {
      report(type === 'svg' ? uiText('El SVG supera los 512 KB.') : uiText('La imagen supera los 8 MB.'), 'error');
      return;
    }
    const color = isColor();
    const headers = {'X-Mesa': color ? 'color' : 'design', 'X-Mesa-Format': type, 'X-Mesa-Captura': captureId};
    const parameters = ['operation', 'x', 'y', 'width', 'rotation', 'power', 'speed', 'passes', 'thickness', 'method', 'pitch', 'threshold'];
    for (const name of parameters) headers[`X-Mesa-${name}`] = field(name).value;
    if (type === 'image') headers['X-Mesa-rotation'] = '0';
    if (color) headers['X-Mesa-Giro'] = field('rotation').value;
    invalidate();
    const revision = designRevision;
    busy = true;
    report(color ? uiText('Preparando la vista de color…') : uiText('Calculando el recorrido…'));
    render();
    try {
      const response = await fetch(color ? '/api/color/preview' : '/api/design/preview', {method: 'POST', headers, body: source});
      if (!response.ok) throw new Error(uiText(await response.text()));
      const previewBlob = await response.blob();
      const svg = color ? null : await previewBlob.text();
      if (revision !== designRevision) return;
      planId = response.headers.get('X-Mesa-Plan') ?? '';
      planInstance = response.headers.get('X-Mesa-Instance') ?? '';
      if (color) {
        const bounds = (response.headers.get('X-Mesa-Bounds') ?? '').split(',').map(Number);
        if (bounds.length !== 4 || !bounds.every(Number.isFinite)) throw new Error(uiText('No pude colocar la vista previa.'));
        colorSize = bounds;
        inkHelper = response.headers.get('X-Mesa-Ink-Helper') !== 'no';
        if (!inkHelper) report(uiText('Falta el generador de datos de tinta en este equipo: puedes ver la vista previa y guardar el borrador, pero no imprimir.'), 'error');
        for (const [i, key] of ['left', 'top', 'width', 'height'].entries())
          preview.style.setProperty(`--design-${key}`, `${bounds[i] / (i % 2 === 0 ? 432 : 339) * 100}%`);
        preview.classList.add('color-preview');
      } else duration = Number(response.headers.get('X-Mesa-Seconds'));
      if (!color) window.jobPlan = {plan: planId, instance: planInstance, seconds: duration, svg};
      replaceImage(preview, URL.createObjectURL(previewBlob));
      report(color ? captureId ? uiText('Vista de color lista. Comprueba la pieza con otra foto.')
        : uiText('Vista de color lista. Toma una foto para colocarla sobre la pieza real.')
        : captureId ? uiText('Trazado calculado. Puedes comprobarlo sobre una foto nueva.')
        : uiText('Trazado calculado. Toma una foto si quieres colocarlo sobre la pieza real.'), 'done');
    } catch (error) {
      if (revision === designRevision) report(error instanceof TypeError ? uiText('No pude conectar con Taller M2.') : error.message, 'error');
    } finally {
      busy = false;
      render();
    }
  }

  file.addEventListener('change', () => {
    if ((selectedFormat() === 'image' && field('operation').value === 'cut') ||
        (selectedFormat() === 'svg' && isColor())) field('operation').value = 'engrave';
    fitNoteTouched = false;
    replacePlacement = Boolean(captureId && selectedFormat());
    invalidate();
    report(replacePlacement ? uiText('Indica el centro del dibujo sobre la foto.') : '');
    render();
    if (isColor()) refreshColor();
  });
  form.addEventListener('input', (event) => {
    if (event.target === fitReference) return;
    if (event.target === file || event.target === present || event.target === visual) return;
    if (event.target === field('x') || event.target === field('y')) replacePlacement = false;
    invalidate();
    report();
    render();
    if (event.target === field('operation')) {
      fitNoteTouched = false;
      if (isColor()) refreshColor();
      else ++colorInspection;
    }
  });
  bed.addEventListener('click', (event) => {
    if (busy || window.laserController?.active() || !selectedFormat()) return;
    const bounds = bed.getBoundingClientRect();
    field('x').value = (Math.max(0, Math.min(1, (event.clientX - bounds.left) / bounds.width)) * 432).toFixed(1);
    field('y').value = (Math.max(0, Math.min(1, (event.clientY - bounds.top) / bounds.height)) * 339).toFixed(1);
    replacePlacement = false;
    invalidate();
    report();
    render();
  });
  form.addEventListener('submit', calculate);
  capture.addEventListener('click', () => takePhoto(false));
  review.addEventListener('click', () => takePhoto(true));
  present.addEventListener('change', render);
  visual.addEventListener('change', render);
  liveButton.addEventListener('click', () => live.toggle());
  window.addEventListener('hashchange', () => { if (location.hash !== '#diseno') live.stop(); });
  field('color-refresh').addEventListener('click', refreshColor);
  async function stageNow() {
    const color = isColor();
    if (busy || !liveSeen || !visual.checked || !present.checked || !planId || !checked || !window.laserController ||
        (color && (!colorReady || colorReading || !inkHelper))) return;
    const revision = designRevision;
    busy = true;
    render();
    try {
      await live.stop();
      if (revision !== designRevision) return;
      await window.laserController.command('stage', planId, planInstance, true);
      checked = false;
      present.checked = false;
      if (revision === designRevision) report(uiText('Preparación solicitada. El seguimiento aparece arriba.'));
    } catch (error) {
      report(error.message, 'error');
    } finally {
      busy = false;
      render();
    }
  }
  prepare.addEventListener('click', stageNow);
  fitButton.addEventListener('click', fitToPrint);
  lastButton.addEventListener('click', useLastPlacement);
  fitReference.addEventListener('change', () => { fitNoteTouched = false; render(); });
  $('#design-draft').addEventListener('click', async () => {
    if (busy || !liveSeen || !visual.checked || !planId || !checked || !colorReady || colorReading || prepared) return;
    const revision = designRevision;
    busy = true;
    render();
    try {
      await live.stop();
      if (revision !== designRevision) return;
      const response = await fetch('/api/color/prepare', {method: 'POST',
        headers: {'X-Mesa': 'color', 'X-Mesa-Plan': planId, 'X-Mesa-Instance': planInstance}});
      const message = uiText(await response.text());
      if (revision !== designRevision) return;
      if (!response.ok) throw new Error(message);
      prepared = true;
      field('color-source').href = `/api/color/source?plan=${encodeURIComponent(planId)}`;
      field('color-draft').href = `/api/color/draft?plan=${encodeURIComponent(planId)}`;
      report(message, 'done');
    } catch (error) {
      if (revision === designRevision) report(error.message, 'error');
    } finally {
      busy = false;
      render();
    }
  });
  window.addEventListener('laser-state', render);
  render();
}
