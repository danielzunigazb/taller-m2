'use strict';
{
  const headerSize = 5;
  const maximumFrame = 1024 * 1024;
  const cameraNames = {far: uiText('mesa'), near: uiText('cabezal'), side: uiText('lateral')};

  // Un visor de vídeo en vivo ligado a un <canvas>. El servidor solo admite una sesión a la vez.
  function createLive({canvas, camera, rectify = () => false, message, onState = () => {}, onFrame = () => {}}) {
    const context = canvas.getContext('2d', {alpha: false});
    let connection = null;

    async function draw(bytes, current) {
      const frame = await createImageBitmap(new Blob([bytes], {type: 'image/jpeg'}));
      try {
        if (current !== connection || current.abort.signal.aborted) return;
        if (canvas.width !== frame.width || canvas.height !== frame.height) {
          canvas.width = frame.width;
          canvas.height = frame.height;
        }
        context.drawImage(frame, 0, 0);
        canvas.hidden = false;
        const now = performance.now();
        if (current.frames === 0 && !current.started) {
          current.started = now;
          message(uiText('Vídeo en vivo.'));
        }
        ++current.frames;
        if (now - current.started >= 1000) {
          message(uiText`Vídeo en vivo · ${Math.round(current.frames * 1000 / (now - current.started))} fps`);
          current.frames = 0;
          current.started = now;
        }
        onFrame();
      } finally {
        frame.close();
      }
    }

    async function showStream(body, current) {
      const reader = body.getReader();
      const header = new Uint8Array(headerSize);
      const view = new DataView(header.buffer);
      let headerUsed = 0, payload = null, used = 0, kind = 0;
      try {
        for (;;) {
          const {done, value} = await reader.read();
          if (done || current.abort.signal.aborted) break;
          let offset = 0;
          while (offset < value.length) {
            if (!payload) {
              const n = Math.min(headerSize - headerUsed, value.length - offset);
              header.set(value.subarray(offset, offset + n), headerUsed);
              offset += n;
              headerUsed += n;
              if (headerUsed < headerSize) continue;
              kind = header[0];
              const length = view.getUint32(1);
              if ((kind !== 1 && kind !== 2) || !length || length > maximumFrame) throw new Error(uiText('El servidor devolvió una trama de vídeo no válida.'));
              payload = new Uint8Array(length);
              used = 0;
            }
            const n = Math.min(payload.length - used, value.length - offset);
            payload.set(value.subarray(offset, offset + n), used);
            offset += n;
            used += n;
            if (used === payload.length) {
              if (kind === 2) throw new Error(new TextDecoder().decode(payload));
              await draw(payload, current);
              payload = null;
              headerUsed = 0;
            }
          }
        }
      } finally {
        await reader.cancel().catch(() => {});
        reader.releaseLock();
      }
    }

    async function waitForRelease() {
      // El servidor cierra primero la cámara; soltar la conexión HTTP por sí sola no la libera de inmediato.
      for (let i = 0; i < 24; i++) {
        try {
          const response = await fetch('/api/machine/live');
          if (!response.ok || !(await response.json()).open) break;
        } catch { break; }
        await new Promise((resolve) => setTimeout(resolve, 350));
      }
    }

    async function begin() {
      if (!context || !window.createImageBitmap) {
        message(uiText('Este navegador no puede mostrar el vídeo. Todavía puedes tomar fotos.'), 'alert');
        return;
      }
      const name = camera();
      let release;
      const current = {abort: new AbortController(), frames: 0, started: null, accepted: false, finished: new Promise((r) => { release = r; })};
      connection = current;
      onState(true, false);
      message(uiText`Abriendo la cámara de ${cameraNames[name]}…`);
      try {
        const headers = {'X-Mesa': 'video', 'X-Mesa-Camera': name};
        if (rectify()) headers['X-Mesa-Rectify'] = 'yes';
        const response = await fetch('/api/machine/live', {method: 'POST', headers, signal: current.abort.signal});
        if (!response.ok) throw new Error(uiText(await response.text()));
        current.accepted = true;
        await showStream(response.body, current);
        if (!current.abort.signal.aborted) message(uiText('Se cerró el vídeo.'), 'alert');
      } catch (error) {
        if (!current.abort.signal.aborted) message(error instanceof TypeError ? uiText('Se perdió la conexión de vídeo.') : error.message, 'alert');
      } finally {
        if (current.accepted && current.abort.signal.aborted) await waitForRelease();
        connection = null;
        canvas.hidden = true;
        if (current.abort.signal.aborted) message(uiText('Vídeo cerrado.'));
        onState(false, false);
        release();
      }
    }

    function stop() {
      const current = connection;
      if (!current) return Promise.resolve();
      if (!current.abort.signal.aborted) {
        current.abort.abort();
        onState(true, true);
        message(uiText('Cerrando el vídeo…'));
      }
      return current.finished;
    }

    return {toggle: () => (connection ? stop() : begin()), stop, start: () => (connection ? Promise.resolve() : begin()), get active() { return Boolean(connection); }};
  }
  window.createLive = createLive;

  // ---- Máquina: cualquiera de las tres cámaras, imagen original
  const button = $('#machine-live');
  const note = $('#machine-photo-message');
  const machine = createLive({
    canvas: $('#machine-live-frame'),
    camera: () => $('input[name="machine-camera"]:checked').value,
    message: (text, tone = '') => {
      note.textContent = text;
      note.dataset.tone = tone;
      if (tone === 'alert') window.machineNotices.inline(note, 'Cámara');
    },
    onState: (open, stopping) => {
      button.setAttribute('aria-pressed', String(open));
      button.disabled = stopping;
      button.querySelector('span').textContent = stopping ? uiText('Cerrando vídeo…') : open ? uiText('Cerrar vídeo') : uiText('Ver en vivo');
      window.dispatchEvent(new CustomEvent('machine-video', {detail: {open}}));
    },
  });
  button.addEventListener('click', () => machine.toggle());
  window.addEventListener('hashchange', () => { if (location.hash !== '#maquina') machine.stop(); });
  window.addEventListener('pagehide', () => machine.stop());
}
