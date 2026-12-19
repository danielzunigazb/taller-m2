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
  const numbers = new Intl.NumberFormat('es', {maximumFractionDigits: 2});
  const prompts = {
    'guide-on': ['Encender luz de guía', 'La M2 emitirá luz láser débil con la tapa cerrada.', 'Estoy delante de la M2 y la tapa está cerrada.'],
    distance: ['Medir distancia', 'El sensor bajará en la posición actual del cabezal.', 'Estoy delante de la M2; debajo del sensor hay una superficie plana y libre.'],
    vibration: ['Calibrar vibración', 'La M2 moverá el cabezal durante varios minutos.', 'Estoy delante de la M2 y el recorrido está libre.'],
    gyro: ['Calibrar giroscopio', 'La M2 debe estar quieta y no se debe tocar durante la calibración.', 'Estoy delante de la M2 y está sobre una superficie plana.'],
    'clean-head': ['Registrar limpieza del cabezal', 'La M2 reiniciará el contador del cabezal.', 'Ya limpié el cabezal.'],
    'clean-sensor': ['Registrar limpieza del sensor', 'La M2 reiniciará el contador del sensor de contacto.', 'Ya limpié el sensor.'],
    rename: ['Cambiar nombre', 'El nombre quedará guardado en esta M2.', 'Confirmo el nombre indicado.'],
    'beep-on': ['Activar pitidos', 'Este ajuste queda guardado en la máquina.', 'Confirmo que quiero activar los pitidos.'],
    'beep-off': ['Silenciar pitidos', 'Este ajuste queda guardado en la máquina.', 'Confirmo que quiero silenciar los pitidos.'],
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
      ? `${numbers.format((work - clean) / 3600)} h de uso desde la limpieza registrada`
      : 'Sin lectura del contador';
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
    $('#maintenance-bar-title').textContent = state.guideGuard ? 'Luz de guía' : 'Mantenimiento';
    $('#maintenance-bar-message').textContent = error || state.message || '';
    $('#maintenance-guide-reading').textContent = state.guide === true ? 'Última orden: encender'
      : state.guide === false ? 'Última orden: apagar' : 'Sin confirmación';
    result.textContent = error || (state.distance
      ? `${state.message} ${numbers.format(state.distance)} mm.`
      : state.message || 'Elige una herramienta.');
    result.dataset.tone = error || state.phase === 'failed' || state.phase === 'unknown' ? 'alert' : '';
    $('#maintenance-machine').textContent = state.laserBusy ? 'Hay un trabajo láser'
      : state.live ? 'La cámara está en vivo'
      : state.running ? 'Mando en curso' : state.guideGuard ? 'Apaga la guía para usar otros mandos'
      : state.uncertain ? 'Reposo sin confirmar' : idle() ? (machine.lid?.state === false
        ? 'En reposo · Tapa cerrada' : machine.lid?.state === true ? 'En reposo · Tapa abierta' : 'En reposo · Tapa sin lectura')
      : machine ? 'La M2 no está en reposo' : 'Sin estado confirmado';
    $('#maintenance-head-time').textContent = usedSince(machine?.head?.workTime, machine?.head?.cleanTime);
    $('#maintenance-sensor-time').textContent = usedSince(machine?.head?.workTime, machine?.head?.touchCleanTime);
    $('#maintenance-beep-reading').textContent = machine?.beep === true ? 'Activados' : machine?.beep === false ? 'Silenciados' : 'Sin lectura';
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
      if (!response.ok) throw new Error(await response.text());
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
      if (state.running || state.guideGuard) error = 'Sin conexión con Taller M2. Comprueba el equipo en persona.';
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
      if (!response.ok) throw new Error(await response.text());
      await readMaintenance();
    } catch (failure) {
      error = failure instanceof TypeError ? 'No se confirmó el mando. Comprueba la máquina.' : failure.message;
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
    $('#maintenance-confirm-detail').textContent = action === 'rename' ? `Nuevo nombre: ${name.value.trim()}` : prompt[1];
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
