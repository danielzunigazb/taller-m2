'use strict';
{
  const bar = $('#laser-bar');
  const fullscreen = $('#fullscreen');
  const check = $('#laser-present');
  const state = $('#laser-state');
  const message = $('#laser-message');
  const titles = {
    preparing: 'Midiendo y preparando', ready: 'Listo para iniciar', starting: 'Iniciando',
    running: 'Trabajo en marcha', paused: 'En pausa', stopping: 'Parando',
    stopped: 'Trabajo detenido', finished: 'La M2 informó que terminó',
    failed: 'Preparación interrumpida', unknown: 'Estado sin confirmar',
  };
  const live = new Set(['preparing', 'ready', 'starting', 'running', 'paused', 'stopping', 'unknown']);
  const buttons = Object.fromEntries(['start', 'pause', 'resume', 'stop'].map((name) => [name, $(`#laser-${name}`)]));
  let current = {phase: 'idle'};
  let refreshing = false;
  let sent = false;
  let problem = '';
  let offline = false;

  if (document.fullscreenEnabled && document.documentElement.requestFullscreen) {
    fullscreen.hidden = false;
    fullscreen.addEventListener('click', async () => {
      try {
        if (document.fullscreenElement) await document.exitFullscreen();
        else await document.documentElement.requestFullscreen();
      } catch {
        fullscreen.querySelector('span').textContent = 'Pantalla completa (F11)';
      }
    });
    document.addEventListener('fullscreenchange', () => {
      fullscreen.querySelector('span').textContent = document.fullscreenElement ? 'Salir de pantalla completa' : 'Pantalla completa';
    });
  }
  new ResizeObserver(() => {
    document.documentElement.style.setProperty('--laser-height', `${bar.getBoundingClientRect().height}px`);
  }).observe(bar);

  function render() {
    const phase = current.phase;
    bar.hidden = phase === 'idle' && !current.simulation;
    const ink = current.settings?.kind === 'ink';
    const title = ink && phase === 'running' ? 'Imprimiendo' : (titles[phase] ?? (ink ? 'Impresión a color' : 'Trabajo láser'));
    state.textContent = current.simulation ? `Simulación · ${title}` : title;
    const settings = current.settings;
    const number = new Intl.NumberFormat('es', {maximumFractionDigits: 2});
    $('#laser-settings').textContent = settings && ink ? `${settings.operation} · módulo de tinta`
      : settings
      ? `${settings.operation} · ${number.format(settings.power)} % · ${number.format(settings.speed)} mm/s · ${settings.passes} ${settings.passes === 1 ? 'pasada' : 'pasadas'}`
      : '';
    const measured = phase === 'ready' && Number.isFinite(current.distance)
      ? ` Distancia: ${number.format(current.distance)} mm.` : '';
    message.textContent = offline && live.has(phase)
      ? 'Sin conexión con Taller M2. Si necesitas parar el equipo, usa el paro físico o abre la tapa.'
      : `${problem || current.message || ''}${measured}`;
    const needsCheck = phase === 'ready' || phase === 'paused';
    $('#laser-confirm').hidden = !needsCheck;
    buttons.start.hidden = phase !== 'ready';
    buttons.start.textContent = ink ? 'Iniciar impresión' : 'Iniciar láser';
    buttons.pause.hidden = phase !== 'running' || ink;   // una impresión de tinta no se pausa
    buttons.resume.hidden = phase !== 'paused' || ink;
    buttons.stop.hidden = !live.has(phase);
    buttons.start.disabled = buttons.resume.disabled = sent || offline || current.pending || !check.checked;
    buttons.pause.disabled = sent || offline || current.pending;
    buttons.stop.disabled = offline || phase === 'stopping';
  }

  async function refresh() {
    if (refreshing) return;
    refreshing = true;
    try {
      const response = await fetch('/api/laser');
      if (!response.ok) throw new Error();
      const next = await response.json();
      const changed = next.phase !== current.phase || next.plan !== current.plan;
      if (changed) {
        check.checked = false;
        problem = '';
      }
      current = next;
      offline = false;
      if (changed) window.dispatchEvent(new Event('laser-state'));
    } catch {
      offline = true;
    } finally {
      refreshing = false;
      render();
    }
  }

  async function command(action, id, present = false) {
    if (sent && action !== 'stop') throw new Error('Ya se está enviando un mando.');
    sent = true;
    problem = '';
    render();
    try {
      const response = await fetch('/api/laser', {
        method: 'POST',
        headers: {'X-Mesa': 'laser', 'X-Mesa-Action': action, 'X-Mesa-Plan': id, 'X-Mesa-Present': present ? 'yes' : 'no'},
      });
      if (!response.ok) throw new Error(await response.text());
    } catch (error) {
      throw new Error(error instanceof TypeError ? 'No se confirmó el mando. Comprueba la máquina antes de repetirlo.' : error.message);
    } finally {
      sent = false;
      await refresh();
    }
  }

  for (const [action, button] of Object.entries(buttons)) {
    button.addEventListener('click', async () => {
      try {
        if (action === 'start' || action === 'resume') await window.designLive?.stop();
        await command(action, current.plan, check.checked);
      } catch (error) {
        problem = error.message;
        render();
      }
    });
  }
  check.addEventListener('change', render);
  window.laserController = {command, active: () => live.has(current.phase), current: () => current};
  refresh();
  window.setInterval(refresh, 750);
}
