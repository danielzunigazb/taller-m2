'use strict';
{
  const cameras = {far: 'mesa', near: 'cabezal', side: 'lateral'};
  const machineStates = {
    Idle: 'En reposo', WorkReady: 'Trabajo preparado', WorkPlay: 'En marcha',
    WorkPause: 'En pausa', Measure: 'Midiendo',
  };
  const images = new Map();
  const number = new Intl.NumberFormat('es', {maximumFractionDigits: 1});
  const photoButton = $('#machine-capture');
  const liveButton = $('#machine-live');
  const refresh = $('#machine-refresh');
  const photoMessage = $('#machine-photo-message');
  const statusMessage = $('#machine-status-message');
  const light = $('#machine-light');
  const brightness = $('#machine-brightness');
  const applyLight = $('#machine-apply-light');
  const lightMessage = $('#machine-light-message');
  const controlRefresh = $('#control-refresh');
  const enableMovement = $('#control-enable');
  const commands = [...document.querySelectorAll('[data-control]')];
  const jogActions = new Set(['x-', 'x+', 'y-', 'y+']);
  const homeActions = new Set(['home', 'home-z']);
  let hasStatus = false;
  let idle = false;
  let writing = false;
  let levels = {};
  let closed = false;
  let controlling = false;
  let coordinates = null;
  let takingPhoto = false;
  let videoOpen = false;

  function openSection() {
    const names = {inicio: 'Inicio', nuevo: 'Nuevo proyecto', mesa: 'Dividir hoja', editor: 'Editor', diseno: 'Procesar', maquina: 'Máquina', control: 'Control', mantenimiento: 'Mantenimiento'};
    const hash = location.hash.slice(1);
    const page = Object.hasOwn(names, hash) ? hash : 'inicio';
    for (const id of Object.keys(names)) {
      $(`#page-${id}`).hidden = id !== page;
      const link = $(`#nav-${id}`);
      if (link && id === page) link.setAttribute('aria-current', 'page');
      else if (link) link.removeAttribute('aria-current');
    }
    document.title = `${names[page]} · Taller M2`;
    window.currentPage = page;
    window.dispatchEvent(new CustomEvent('section', {detail: page}));
    if (page !== 'control') enableMovement.checked = false;
    renderControl();
    if ((page === 'control' || (page === 'maquina' && !hasStatus)) && !refresh.disabled) readStatus();
  }

  function setField(id, value, tone = '') {
    const element = $(id);
    element.textContent = value ?? 'Sin lectura';
    element.dataset.tone = tone;
  }

  function renderStatus(status) {
    const job = status.job?.state;
    const moving = status.job?.motion_status;
    const homing = status.job?.homing_status;
    idle = job === 'Idle' && moving === false && homing === false;
    levels = status.lights ?? {};
    for (const option of light.options) option.disabled = !Number.isInteger(levels[option.value]);
    light.disabled = !Object.keys(levels).length;
    if (light.selectedOptions[0]?.disabled) light.value = Object.keys(levels)[0] ?? light.value;
    renderLight();
    let jobLabel = machineStates[job] ?? (job ? 'Otro estado' : null);
    if (homing) jobLabel = 'Volviendo al inicio';
    else if (moving && job === 'Idle') jobLabel = 'En movimiento';
    setField('#machine-job', jobLabel, job === 'Idle' && !moving && !homing ? 'ready' : '');
    const lid = status.lid?.state;
    closed = lid === false;
    coordinates = status.position ?? null;
    setField('#machine-lid', lid === true ? 'Abierta' : lid === false ? 'Cerrada' : null, lid === true ? 'alert' : '');
    const type = status.head?.type;
    const print = type === 'PRINT';
    const laser = /^(?:LASER_)(BLUE|RED)_(\d+)W$/.exec(type ?? '');
    const headLabel = laser ? `Láser ${laser[1] === 'BLUE' ? 'azul' : 'rojo'} ${laser[2]} W` : type;
    setField('#machine-head', print ? 'Módulo de color' : headLabel);
    setField('#machine-firmware', status.firmware);
    const riser = status.pallet?.raiseKit_connected;
    setField('#machine-riser', riser === true ? 'Conectado (sin control en la web)' : riser === false ? 'No conectado' : null);
    $('#machine-temperature-row').hidden = print;
    const temperature = status.temperature?.temp;
    setField('#machine-temperature', typeof temperature === 'number' ? `${number.format(temperature)} °C` : null);
    $('#machine-ink').hidden = !print;
    if (print) {
      for (const channel of ['C', 'M', 'Y', 'K']) {
        const value = status.ink?.[channel];
        setField(`#ink-${channel}`, typeof value === 'number' && value >= 0 && value <= 100 ? `${number.format(value)} %` : null);
      }
      const capOff = status.cap?.status;
      setField('#ink-cap', capOff === true ? 'Retirada' : capOff === false ? 'Colocada' : null);
    }
    renderControl();
  }

  function actionValue(action) {
    if (jogActions.has(action)) return Number($('#control-step').value);
    if (homeActions.has(action)) return 1;
    const input = $(`#control-${action}`);
    return input instanceof HTMLInputElement ? input.valueAsNumber : Number(input.value);
  }

  function renderControl() {
    const ready = idle && closed;
    const xyz = ['x', 'y', 'z'].map((axis) => coordinates?.[axis]);
    const known = xyz.every(Number.isFinite);
    const raised = known && Math.abs(xyz[2]) <= 0.05;
    $('#control-state').textContent = ready ? 'En reposo · Tapa cerrada'
      : hasStatus ? 'Mandos bloqueados · Comprueba estado y tapa' : 'Sin estado confirmado';
    $('#control-position').textContent = known
      ? xyz.map((value, i) => `${'XYZ'[i]} ${number.format(value)} mm`).join(' · ')
      : 'Sin lectura de posición';
    controlRefresh.disabled = controlling || refresh.disabled;
    enableMovement.disabled = !ready || controlling;
    for (const button of commands) {
      const action = button.dataset.control;
      const jog = jogActions.has(action);
      const motion = jog || homeActions.has(action);
      const value = actionValue(action);
      button.disabled = !ready || controlling || refresh.disabled
        || (motion && !enableMovement.checked) || (jog && !raised)
        || !Number.isInteger(value) || value < 0 || value > 100;
    }
  }

  async function issueControl(action) {
    const button = commands.find((item) => item.dataset.control === action);
    if (!button || button.disabled || controlling) return;
    const moving = jogActions.has(action) || homeActions.has(action);
    const note = $(moving ? '#control-motion-message' : '#control-air-message');
    controlling = true;
    renderControl();
    note.dataset.tone = '';
    note.textContent = moving ? 'Esperando confirmación del movimiento…' : 'Aplicando el ajuste…';
    try {
      const response = await fetch('/api/machine/control', {
        method: 'POST',
        headers: {'X-Mesa': 'control', 'X-Mesa-Action': action, 'X-Mesa-Value': String(actionValue(action))},
      });
      const responseText = await response.text();
      if (!response.ok) throw new Error(responseText);
      note.textContent = responseText;
    } catch (error) {
      note.dataset.tone = 'alert';
      note.textContent = error instanceof TypeError ? 'Se perdió la conexión. Verifica la máquina antes de repetir.' : error.message;
      if (moving) enableMovement.checked = false;
    } finally {
      if (moving) await readStatus();
      controlling = false;
      renderControl();
    }
  }

  function renderLight() {
    const level = levels[light.value];
    brightness.value = Number.isInteger(level) ? level : '';
    brightness.disabled = writing || !idle;
    applyLight.disabled = writing || !idle || !Number.isInteger(level);
    lightMessage.dataset.tone = '';
    lightMessage.textContent = Number.isInteger(level) ? `Nivel leído: ${level} %.`
      : 'No hay una lectura para esta luz.';
  }

  async function setLight() {
    const level = brightness.valueAsNumber;
    if (writing || !idle || !Number.isInteger(level) || level < 0 || level > 100) return;
    writing = true;
    light.disabled = true;
    brightness.disabled = true;
    applyLight.disabled = true;
    refresh.disabled = true;
    lightMessage.textContent = 'Aplicando el nivel…';
    try {
      const response = await fetch('/api/machine/light', {
        method: 'POST',
        headers: {'X-Mesa': 'luz', 'X-Mesa-Light': light.value, 'X-Mesa-Brightness': String(level)},
      });
      if (!response.ok) throw new Error(await response.text());
      levels[light.value] = Number(await response.text());
      lightMessage.dataset.tone = '';
      lightMessage.textContent = `Nivel confirmado: ${levels[light.value]} %.`;
      brightness.value = levels[light.value];
    } catch (error) {
      lightMessage.dataset.tone = 'alert';
      lightMessage.textContent = error instanceof TypeError ? 'No pude conectar con el servidor local.' : error.message;
    } finally {
      writing = false;
      light.disabled = false;
      refresh.disabled = false;
      brightness.disabled = !idle;
      applyLight.disabled = !idle || !Number.isInteger(brightness.valueAsNumber);
    }
  }

  async function readStatus() {
    refresh.disabled = true;
    renderControl();
    statusMessage.dataset.tone = '';
    statusMessage.textContent = 'Consultando la M2…';
    try {
      const response = await fetch('/api/machine');
      if (!response.ok) throw new Error(await response.text());
      const status = await response.json();
      hasStatus = true;
      renderStatus(status);
      const time = new Date().toLocaleTimeString('es', {hour: '2-digit', minute: '2-digit'});
      statusMessage.textContent = `${status.name || 'xTool M2'} · Actualizado ${time}`;
    } catch (error) {
      hasStatus = false;
      enableMovement.checked = false;
      renderStatus({});
      statusMessage.dataset.tone = 'alert';
      statusMessage.textContent = error instanceof TypeError ? 'No pude conectar con el servidor local.' : error.message;
    } finally {
      refresh.disabled = false;
      renderControl();
    }
  }

  function selection() {
    return $('input[name="machine-camera"]:checked').value;
  }

  function showPhoto() {
    if (videoOpen) return;
    const camera = selection();
    const image = images.get(camera);
    const photo = $('#machine-photo');
    photo.hidden = !image;
    $('#machine-camera-empty').hidden = Boolean(image);
    $('#machine-camera-caption').textContent = image ? `Foto de ${cameras[camera]} · ${image.time}` : 'Sin captura';
    if (image) {
      photo.src = image.url;
      photo.alt = `Foto de la cámara de ${cameras[camera]} de la M2`;
    } else photo.removeAttribute('src');
  }

  async function takePhoto() {
    if (videoOpen) return;
    const camera = selection();
    takingPhoto = true;
    photoButton.disabled = true;
    liveButton.disabled = true;
    photoMessage.dataset.tone = '';
    photoMessage.textContent = `Tomando foto de la cámara de ${cameras[camera]}…`;
    try {
      const response = await fetch('/api/machine/photo', {
        method: 'POST', headers: {'X-Mesa': 'foto', 'X-Mesa-Camera': camera},
      });
      if (!response.ok) throw new Error(await response.text());
      const url = URL.createObjectURL(await response.blob());
      const old = images.get(camera);
      const time = new Date().toLocaleTimeString('es', {hour: '2-digit', minute: '2-digit'});
      images.set(camera, {url, time});
      showPhoto();
      if (old) URL.revokeObjectURL(old.url);
      if (selection() === camera) photoMessage.textContent = `Foto de ${cameras[camera]} tomada.`;
    } catch (error) {
      photoMessage.dataset.tone = 'alert';
      photoMessage.textContent = error instanceof TypeError ? 'No pude conectar con el servidor local.' : error.message;
    } finally {
      takingPhoto = false;
      photoButton.disabled = false;
      liveButton.disabled = false;
    }
  }

  refresh.addEventListener('click', readStatus);
  controlRefresh.addEventListener('click', readStatus);
  enableMovement.addEventListener('change', renderControl);
  $('#page-control').addEventListener('input', renderControl);
  commands.forEach((button) => button.addEventListener('click', () => issueControl(button.dataset.control)));
  light.addEventListener('change', renderLight);
  brightness.addEventListener('input', () => {
    const value = brightness.valueAsNumber;
    applyLight.disabled = writing || !idle || !Number.isInteger(value) || value < 0 || value > 100;
  });
  applyLight.addEventListener('click', setLight);
  photoButton.addEventListener('click', takePhoto);
  $('.camera-picker').addEventListener('change', () => {
    showPhoto();
    photoMessage.dataset.tone = '';
    photoMessage.textContent = 'Elige una foto o una vista en vivo.';
  });
  window.addEventListener('machine-video', ({detail}) => {
    videoOpen = detail.open;
    photoButton.disabled = takingPhoto || videoOpen;
    $('.camera-picker').disabled = videoOpen;
    if (videoOpen) {
      $('#machine-photo').hidden = true;
      $('#machine-camera-empty').hidden = true;
      $('#machine-camera-caption').textContent = `Cámara de ${cameras[selection()]} · En vivo`;
    } else showPhoto();
  });
  window.addEventListener('hashchange', openSection);
  openSection();
}
