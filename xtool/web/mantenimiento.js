'use strict';
{
  const page = $('#page-mantenimiento');
  const dialog = $('#maintenance-confirm');
  const check = $('#maintenance-confirm-check');
  const apply = $('#maintenance-confirm-apply');
  const refreshButton = $('#maintenance-refresh');
  const result = $('#maintenance-result');
  const name = $('#maintenance-name');
  const buttons = [...document.querySelectorAll('[data-maint]')];
  const firstRead = {phase: 'idle'};
  const numbers = new Intl.NumberFormat(uiLanguage, {maximumFractionDigits: 2});
  const prompts = {
    'guide-on': [uiText('Encender luz de guía'), uiText('La M2 emitirá luz láser débil con la tapa cerrada.'), uiText('Estoy delante de la M2 y la tapa está cerrada.')],
    distance: [uiText('Medir distancia'), uiText('El sensor bajará en la posición actual del cabezal.'), uiText('Estoy delante de la M2; debajo del sensor hay una superficie plana y libre.')],
    vibration: [uiText('Calibrar vibración'), uiText('La M2 moverá el cabezal durante varios minutos.'), uiText('Estoy delante de la M2 y el recorrido está libre.')],
    gyro: [uiText('Calibrar giroscopio'), uiText('La M2 debe estar quieta y no se debe tocar durante la calibración.'), uiText('Estoy delante de la M2 y está sobre una superficie plana.')],
    'clean-head': [uiText('Registrar limpieza del cabezal'), uiText('La M2 reiniciará el contador del cabezal.'), uiText('Ya limpié el cabezal.')],
    'clean-sensor': [uiText('Registrar limpieza del sensor'), uiText('La M2 reiniciará el contador del sensor de contacto.'), uiText('Ya limpié el sensor.')],
    rename: [uiText('Cambiar nombre'), uiText('El nombre quedará guardado en esta M2.'), uiText('Confirmo el nombre indicado.')],
    'beep-on': [uiText('Activar pitidos'), uiText('Este ajuste queda guardado en la máquina.'), uiText('Confirmo que quiero activar los pitidos.')],
    'beep-off': [uiText('Silenciar pitidos'), uiText('Este ajuste queda guardado en la máquina.'), uiText('Confirmo que quiero silenciar los pitidos.')],
  };
  let state = firstRead, machine = null, pending = '', posting = false;
  let error = '', opening = false, reading = false, loaded = false, dirty = false;

  function contactAction(action) {
    return ['guide-on', 'distance', 'vibration', 'gyro'].includes(action);
  }

  function idle() {
    return machine?.job?.state === 'Idle' && machine.job.homing_status === false && machine.job.motion_status === false;
  }

  function available(action) {
    if (state.laserBusy || state.live || posting || !loaded) return false;
    if (action === 'stop-vibration') return state.running && state.action === 'vibration' && !state.stopping;
    if (state.running) return false;
    if (action === 'guide-off') return true;
    if (state.guideGuard) return false;
    if (action === 'verify-idle') return state.uncertain;
    if (state.uncertain || !idle()) return false;
    if (contactAction(action) && machine?.lid?.state !== false) return false;
    if (action === 'guide-on' && !machine.head?.type?.startsWith('LASER_')) return false;
    if (action === 'rename') return Boolean(name.value.trim() && name.value.trim() !== machine.name);
    if (action === 'beep-on' || action === 'beep-off') return machine.beep !== (action === 'beep-on');
    return true;
  }

  function usedSince(work, clean) {
    return Number.isFinite(work) && Number.isFinite(clean) && clean >= 0 && clean <= work
      ? uiText`${numbers.format((work - clean) / 3600)} h de uso desde la limpieza registrada`
      : uiText('Sin lectura del contador');
  }

  function render() {
    const guideOff = $('#maintenance-guide-stop');
    const vibrationStop = $('#maintenance-vibration-stop');
    const verify = $('#maintenance-verify');
    const barVisible = Boolean(state.running || state.guideGuard || state.uncertain);
    $('#maintenance-bar').hidden = !barVisible;
    guideOff.hidden = !state.guideGuard;
    vibrationStop.hidden = !state.running || state.action !== 'vibration';
    verify.hidden = !state.uncertain || state.running || state.guideGuard;
    $('#maintenance-bar-title').textContent = state.guideGuard ? uiText('Luz de guía') : uiText('Mantenimiento');
    const message = uiText(state.message);
    $('#maintenance-bar-message').textContent = error || message || '';
    $('#maintenance-guide-reading').textContent = state.guide === true ? uiText('Última orden: encender')
      : state.guide === false ? uiText('Última orden: apagar') : uiText('Sin confirmación');
    const text = error || (state.distance
      ? `${message} ${numbers.format(state.distance)} mm.`
      : message || uiText('Elige una herramienta.'));
    if (result.textContent !== text) result.textContent = text;
    result.dataset.tone = error || state.phase === 'failed' || state.phase === 'unknown' ? 'alert' : '';
    const key = `${state.id}:${state.action}:${state.phase}`;
    if (!barVisible && !posting && (error || ['done', 'failed'].includes(state.phase))) {
      window.machineNotices.inline(result, 'Mantenimiento', {key});
    } else {
      window.machineNotices.reset(result);
      if (barVisible && (state.message || error)) window.machineNotices.record('Mantenimiento', text, {key, alert: Boolean(result.dataset.tone)});
    }
    $('#maintenance-machine').textContent = state.laserBusy ? uiText('Hay un trabajo láser')
      : state.live ? uiText('La cámara está en vivo')
      : state.running ? uiText('Mando en curso') : state.guideGuard ? uiText('Apaga la guía para usar otros mandos')
      : state.uncertain ? uiText('Reposo sin confirmar') : idle() ? (machine.lid?.state === false
        ? uiText('En reposo · Tapa cerrada') : machine.lid?.state === true ? uiText('En reposo · Tapa abierta') : uiText('En reposo · Tapa sin lectura'))
      : machine ? uiText('La M2 no está en reposo') : uiText('Sin estado confirmado');
    $('#maintenance-head-time').textContent = usedSince(machine?.head?.workTime, machine?.head?.cleanTime);
    $('#maintenance-sensor-time').textContent = usedSince(machine?.head?.workTime, machine?.head?.touchCleanTime);
    $('#maintenance-beep-reading').textContent = machine?.beep === true ? uiText('Activados') : machine?.beep === false ? uiText('Silenciados') : uiText('Sin lectura');
    refreshButton.disabled = reading || state.running || state.laserBusy;
    buttons.forEach((button) => { button.disabled = !available(button.dataset.maint); });
    apply.disabled = !pending || !check.checked || !available(pending);
  }

  async function readMachine() {
    if (reading || state.running || state.laserBusy) return;
    reading = true;
    render();
    try {
      const response = await fetch('/api/machine');
      if (!response.ok) throw new Error();
      machine = await response.json();
      if (!dirty) name.value = machine.name ?? '';
    } catch {
      machine = null;
    } finally {
      reading = false;
      render();
    }
  }

  async function readMaintenance() {
    if (opening) return;
    opening = true;
    try {
      const response = await fetch('/api/maintenance');
      if (!response.ok) throw new Error(uiText(await response.text()));
      const next = await response.json();
      const previous = state;
      state = next;
      loaded = true;
      if ((previous.running && !next.running) || (previous.id !== next.id && next.phase === 'done')) {
        if (next.action === 'rename' && next.phase === 'done') dirty = false;
        if (!page.hidden) readMachine();
      }
    } catch {
      loaded = false;
      if (state.running || state.guideGuard) error = uiText('Sin conexión con Taller M2. Comprueba el equipo en persona.');
    } finally {
      opening = false;
      render();
    }
  }

  async function execute(action, confirmed = false) {
    if (!available(action)) return;
    posting = true;
    error = '';
    render();
    try {
      const input = {action, confirmed};
      if (action === 'rename') input.name = name.value.trim();
      const response = await fetch('/api/maintenance', {
        method: 'POST', headers: {'X-Mesa': 'maintenance', 'Content-Type': 'application/json'},
        body: JSON.stringify(input),
      });
      if (!response.ok) throw new Error(uiText(await response.text()));
      await readMaintenance();
    } catch (failure) {
      error = failure instanceof TypeError ? uiText('No se confirmó el mando. Comprueba la máquina.') : failure.message;
    } finally {
      posting = false;
      render();
    }
  }

  function choose(action) {
    if (!available(action)) return;
    const prompt = prompts[action];
    if (!prompt) {
      execute(action);
      return;
    }
    pending = action;
    $('#maintenance-confirm-title').textContent = prompt[0];
    $('#maintenance-confirm-detail').textContent = action === 'rename' ? uiText`Nuevo nombre: ${name.value.trim()}` : prompt[1];
    $('#maintenance-confirm-label').textContent = prompt[2];
    check.checked = false;
    dialog.showModal();
    check.focus();
    render();
  }

  buttons.forEach((button) => button.addEventListener('click', () => choose(button.dataset.maint)));
  name.addEventListener('input', () => { dirty = true; render(); });
  check.addEventListener('change', render);
  apply.addEventListener('click', () => {
    if (!pending || !check.checked) return;
    const action = pending;
    dialog.close();
    execute(action, true);
  });
  $('#maintenance-confirm-back').addEventListener('click', () => dialog.close());
  dialog.addEventListener('close', () => { pending = ''; });
  refreshButton.addEventListener('click', () => { readMaintenance(); readMachine(); });
  window.addEventListener('hashchange', () => {
    if (location.hash === '#mantenimiento') readMachine();
    else if (dialog.open) dialog.close();
  });
  window.setInterval(readMaintenance, 1100);
  if (location.hash === '#mantenimiento') readMachine();
  readMaintenance();
}
