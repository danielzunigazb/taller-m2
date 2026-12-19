'use strict';
{
  const bar = $('#laser-bar');
  const fullscreen = $('#fullscreen');
  const check = $('#laser-present');
  const state = $('#laser-state');
  const message = $('#laser-message');
  const dismiss = $('#laser-dismiss');
  const titles = {
    preparing: uiText('Midiendo y preparando'), ready: uiText('Listo para iniciar'), starting: uiText('Iniciando'),
    running: uiText('Trabajo en marcha'), paused: uiText('En pausa'), stopping: uiText('Parando'),
    stopped: uiText('Trabajo detenido'), finished: uiText('La M2 informó que terminó'),
    failed: uiText('Preparación interrumpida'), unknown: uiText('Estado sin confirmar'),
  };
  const live = new Set(['preparing', 'ready', 'starting', 'running', 'paused', 'stopping', 'unknown']);
  const buttons = Object.fromEntries(['start', 'pause', 'resume', 'stop'].map((name) => [name, $(`#laser-${name}`)]));
  let current = {phase: 'idle'};
  let refreshing = false;
  let sent = false;
  let problem = '';
  let offline = false;
  let noticeId = null, dismissed = null;
  try { dismissed = sessionStorage.getItem('m2.laser.dismissed'); } catch { /* solo en memoria */ }

  if (document.fullscreenEnabled && document.documentElement.requestFullscreen) {
    fullscreen.hidden = false;
    fullscreen.addEventListener('click', async () => {
      try {
        if (document.fullscreenElement) await document.exitFullscreen();
        else await document.documentElement.requestFullscreen();
      } catch {
        fullscreen.querySelector('span').textContent = uiText('Pantalla completa (F11)');
      }
    });
    document.addEventListener('fullscreenchange', () => {
      fullscreen.querySelector('span').textContent = document.fullscreenElement ? uiText('Salir de pantalla completa') : uiText('Pantalla completa');
    });
  }
  function render() {
    const phase = current.phase;
    const ink = current.settings?.kind === 'ink';
    const title = ink && phase === 'running' ? uiText('Imprimiendo') : (titles[phase] ?? (ink ? uiText('Impresión a color') : uiText('Trabajo láser')));
    const displayTitle = current.simulation ? uiText`Simulación · ${title}` : title;
    state.textContent = displayTitle;
    const settings = current.settings;
    const number = new Intl.NumberFormat(uiLanguage, {maximumFractionDigits: 2});
    const operation = uiText(settings?.operation);
    $('#laser-settings').textContent = settings && ink ? uiText`${operation} · módulo de tinta`
      : settings
      ? uiText`${operation} · ${number.format(settings.power)} % · ${number.format(settings.speed)} mm/s · ${settings.passes} ${settings.passes === 1 ? uiText('pasada') : uiText('pasadas')}`
      : '';
    const measured = phase === 'ready' && Number.isFinite(current.distance)
      ? uiText` Distancia: ${number.format(current.distance)} mm.` : '';
    const text = offline && live.has(phase)
      ? uiText('Sin conexión con Taller M2. Si necesitas parar el equipo, usa el paro físico o abre la tapa.')
      : `${problem || uiText(current.message) || ''}${measured}`;
    if (message.textContent !== text) message.textContent = text;
    const terminal = ['finished', 'stopped', 'failed'].includes(phase);
    const instancePrefix = current.instance ? `${current.instance}:` : '';
    noticeId = phase === 'idle' ? null : window.machineNotices.record(ink ? 'Impresión' : 'Trabajo láser',
      text ? `${displayTitle}: ${text.trim()}` : displayTitle,
      {key: `${instancePrefix}${current.plan}:${phase}:${Boolean(current.simulation)}`, alert: phase === 'failed' || phase === 'unknown' || offline});
    const previousDesign = window.currentPage === 'diseno' && current.plan !== window.currentDesignPlan(current.instance);
    bar.hidden = (phase === 'idle' && !current.simulation) ||
      (terminal && (previousDesign || (noticeId != null && dismissed === noticeId)));
    dismiss.hidden = bar.hidden || !terminal;
    const needsCheck = phase === 'ready' || phase === 'paused';
    $('#laser-confirm').hidden = !needsCheck;
    buttons.start.hidden = phase !== 'ready';
    buttons.start.textContent = ink ? uiText('Iniciar impresión') : uiText('Iniciar láser');
    buttons.pause.hidden = phase !== 'running' || ink;   // una impresión de tinta no se pausa
    buttons.resume.hidden = phase !== 'paused' || ink;
    buttons.stop.hidden = !live.has(phase);
    buttons.start.disabled = buttons.resume.disabled = sent || offline || current.pending || !check.checked;
    buttons.pause.disabled = sent || offline || current.pending;
    buttons.stop.disabled = offline || phase === 'stopping';
  }
  dismiss.addEventListener('click', () => {
    if (dismiss.hidden || !noticeId) return;
    dismissed = noticeId;
    try { sessionStorage.setItem('m2.laser.dismissed', dismissed); } catch { /* solo en memoria */ }
    render();
    $('#nav-notificaciones').focus();
  });

  async function refresh() {
    if (refreshing) return;
    refreshing = true;
    try {
      const response = await fetch('/api/laser');
      if (!response.ok) throw new Error();
      const next = await response.json();
      const changed = next.phase !== current.phase || next.plan !== current.plan || next.instance !== current.instance;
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

  async function command(action, id, instance, present = false) {
    if (sent && action !== 'stop') throw new Error(uiText('Ya se está enviando un mando.'));
    sent = true;
    problem = '';
    render();
    try {
      const response = await fetch('/api/laser', {
        method: 'POST',
        headers: {'X-Mesa': 'laser', 'X-Mesa-Action': action, 'X-Mesa-Plan': id,
          'X-Mesa-Instance': instance ?? '', 'X-Mesa-Present': present ? 'yes' : 'no'},
      });
      if (!response.ok) throw new Error(uiText(await response.text()));
    } catch (error) {
      throw new Error(error instanceof TypeError ? uiText('No se confirmó el mando. Comprueba la máquina antes de repetirlo.') : error.message);
    } finally {
      sent = false;
      await refresh();
    }
  }

  for (const [action, button] of Object.entries(buttons)) {
    button.addEventListener('click', async () => {
      const {plan, instance} = current;
      const present = check.checked;
      try {
        if (action === 'start' || action === 'resume') await window.designLive?.stop();
        await command(action, plan, instance, present);
      } catch (error) {
        problem = error.message;
        render();
      }
    });
  }
  check.addEventListener('change', render);
  window.addEventListener('section', render);
  window.laserController = {command, active: () => live.has(current.phase), busy: () => sent || current.pending || live.has(current.phase), current: () => current};
  refresh();
  window.setInterval(refresh, 750);
}
