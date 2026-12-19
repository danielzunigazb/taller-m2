'use strict';
{
  const search = $('#discover-search');
  const list = $('#discover-list');
  const current = $('#discover-current');
  const note = $('#discover-message');
  let timer = 0;
  let connecting = false;

  function say(text, alert = false) {
    note.dataset.tone = alert ? 'alert' : '';
    note.textContent = text;
  }

  function label(device) {
    const parts = [device.ip];
    if (device.sn) parts.push(uiText`Serie ${device.sn}`);
    if (device.firmware) parts.push(`Firmware ${device.firmware}`);
    return parts.join(' · ');
  }

  function render(found) {
    current.textContent = uiText`Máquina actual: ${found.current}`;
    list.replaceChildren();
    list.hidden = !found.devices.length;
    for (const device of found.devices) {
      const item = document.createElement('li');
      const text = document.createElement('div');
      const name = document.createElement('strong');
      const detail = document.createElement('span');
      name.textContent = device.name || (device.scan ? uiText('Posible M2') : uiText('Máquina xTool'));
      detail.textContent = device.m2 ? label(device)
        : device.scan ? uiText`${device.ip} · Responde en el puerto de la M2 (modelo sin confirmar)` : uiText`${label(device)} · No es una M2`;
      text.append(name, detail);
      item.append(text);
      if (device.ip === found.current) item.setAttribute('aria-current', 'true');
      const use = document.createElement('button');
      use.type = 'button';
      use.className = 'secondary';
      use.textContent = device.ip === found.current ? uiText('En uso') : uiText('Usar');
      use.disabled = !(device.m2 || device.scan) || device.ip === found.current || connecting;
      use.addEventListener('click', () => connect(device));
      item.append(use);
      list.append(item);
    }
  }

  async function poll() {
    try {
      const response = await fetch('/api/machine/discover');
      if (!response.ok) throw new Error(uiText(await response.text()));
      const found = await response.json();
      render(found);
      if (found.running) {
        say(found.devices.length ? uiText`Buscando… ${found.devices.length} encontrada(s).` : uiText('Buscando máquinas en la red…'));
        timer = setTimeout(poll, 700);
        return;
      }
      search.disabled = false;
      const m2 = found.devices.filter((device) => device.m2 || device.scan).length;
      say(m2 ? uiText`${m2} máquina(s) encontrada(s). Elige cuál usar.`
        : uiText('No se encontró ninguna M2. Comprueba que está encendida y en la misma red WiFi.'), !m2);
    } catch (error) {
      search.disabled = false;
      say(error instanceof TypeError ? uiText('No pude conectar con el servidor local.') : error.message, true);
    }
  }

  async function start() {
    search.disabled = true;
    say(uiText('Buscando máquinas en la red…'));
    clearTimeout(timer);
    try {
      const response = await fetch('/api/machine/discover', {method: 'POST', headers: {'X-Mesa': 'buscar'}});
      if (!response.ok && response.status !== 409) throw new Error(uiText(await response.text()));
      poll();
    } catch (error) {
      search.disabled = false;
      say(error instanceof TypeError ? uiText('No pude conectar con el servidor local.') : error.message, true);
    }
  }

  async function connect(device) {
    connecting = true;
    for (const button of list.querySelectorAll('button')) button.disabled = true;
    say(uiText`Conectando con ${device.name || device.ip}…`);
    try {
      const response = await fetch('/api/machine/connect', {
        method: 'POST', headers: {'X-Mesa': 'conectar', 'X-Mesa-Host': device.ip},
      });
      if (!response.ok) throw new Error(uiText(await response.text()));
      const result = await response.json();
      say(uiText`Conectado con ${result.name || result.ip}.`);
      $('#machine-refresh').click();
    } catch (error) {
      say(error instanceof TypeError ? uiText('No pude conectar con el servidor local.') : error.message, true);
    } finally {
      connecting = false;
      const response = await fetch('/api/machine/discover').catch(() => null);
      if (response?.ok) render(await response.json());
    }
  }

  async function showCurrent() {
    const response = await fetch('/api/machine/discover').catch(() => null);
    if (response?.ok) current.textContent = uiText`Máquina actual: ${(await response.json()).current}`;
  }

  search.addEventListener('click', start);
  window.addEventListener('section', ({detail}) => { if (detail === 'maquina') showCurrent(); });
}
