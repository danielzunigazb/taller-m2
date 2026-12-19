'use strict';
{
  const KEY = 'm2.job.v1';
  const ACTIVE = new Set(['preparing', 'ready', 'starting', 'running', 'paused', 'stopping', 'unknown']);
  const TITLES = {
    preparing: uiText('Midiendo y preparando'), ready: uiText('Listo para iniciar'), starting: uiText('Iniciando'), running: uiText('Trabajando'),
    paused: uiText('En pausa'), stopping: uiText('Parando'), stopped: uiText('Detenido'), finished: uiText('La M2 informó que terminó'), failed: uiText('Interrumpido'), unknown: uiText('Estado sin confirmar'),
  };
  const bar = $('#laser-progress'), barRow = $('#laser-progress-row'), barEta = $('#laser-eta'), viewLink = $('#laser-view');
  const panel = $('#job-panel'), svg = $('#job-svg'), rest = $('#job-rest'), done = $('#job-done'), head = $('#job-head');
  const preview = $('#design-preview');
  let run = null;          // {plan, seconds, startedAt, pausedMs, pausedAt, ended, result}
  let geometry = null;     // {plan, segs, total, strs, k, doneText}
  try {
    const stored = JSON.parse(localStorage.getItem(KEY) ?? 'null');
    if (stored?.instance) run = stored;
  } catch { /* el seguimiento funciona en memoria */ }
  const save = () => {
    if (!run.instance) return;
    try { localStorage.setItem(KEY, JSON.stringify(run)); } catch { /* el seguimiento funciona en memoria */ }
  };

  const clock = (s) => {
    s = Math.max(0, Math.round(s));
    return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`;
  };

  function matches(record, status) {
    return record?.plan === status.plan && record?.instance === (status.instance ?? '');
  }

  function seconds(status) {
    return matches(window.jobPlan, status) && Number.isFinite(window.jobPlan.seconds) ? window.jobPlan.seconds : null;
  }

  function startRun(status, startedAt) {
    run = {plan: status.plan, instance: status.instance ?? '', seconds: seconds(status),
      startedAt, pausedMs: 0, pausedAt: null, ended: null, result: null};
    save();
  }

  function track(c) {
    const now = Date.now(), ph = c.phase;
    if (ph === 'idle') {
      if (c.plan != null) run = null;
      return;
    }
    if (ph === 'preparing' || ph === 'ready') {
      if (!matches(run, c) || run.ended || run.startedAt) startRun(c, null);
      return;
    }
    if (!matches(run, c)) {
      if (ph === 'running' || ph === 'paused') startRun(c, now);
      else return;
    }
    if (ph === 'running') {
      if (!run.startedAt) run.startedAt = now;
      if (run.pausedAt) { run.pausedMs += now - run.pausedAt; run.pausedAt = null; }
      if (run.seconds == null) run.seconds = seconds(c);
      run.ended = null;
      save();
    } else if (ph === 'paused') {
      if (!run.pausedAt) { run.pausedAt = now; save(); }
    } else if (['finished', 'stopped', 'failed'].includes(ph) && !run.ended) {
      run.ended = now; run.result = ph; save();
    }
  }

  function progress(c) {
    if (!matches(run, c) || !run.startedAt) return null;
    const now = run.ended ?? Date.now();
    const elapsed = (now - run.startedAt - run.pausedMs - (run.pausedAt && !run.ended ? now - run.pausedAt : 0)) / 1000;
    const total = run.seconds;
    const frac = total ? Math.min(elapsed / total, c.phase === 'finished' ? 1 : 0.99) : null;
    return {elapsed, total, frac: c.phase === 'finished' ? 1 : frac, left: total ? total - elapsed : null};
  }

  // ---- animación del recorrido: se dibuja por tramos, en el mismo orden en que los recorre la M2
  function segmentsOf(text) {
    const segs = [];
    const re = /M(-?[\d.]+) (-?[\d.]+)L(-?[\d.]+) (-?[\d.]+)/g;
    let m, total = 0;
    while ((m = re.exec(text)) && segs.length < 400000) {
      const a = [+m[1], +m[2], +m[3], +m[4]], len = Math.hypot(a[2] - a[0], a[3] - a[1]);
      total += len;
      segs.push({a, end: total, d: `M${m[1]} ${m[2]}L${m[3]} ${m[4]}`});
    }
    return {segs, total};
  }
  function prepareGeometry(status) {
    if (matches(geometry, status)) return true;
    if (!matches(window.jobPlan, status) || !window.jobPlan.svg) return false;
    const g = segmentsOf(window.jobPlan.svg);
    if (!g.segs.length) return false;
    geometry = {plan: status.plan, instance: status.instance ?? '', ...g, k: 0, doneText: ''};
    rest.setAttribute('d', g.segs.map((s) => s.d).join(''));
    done.setAttribute('d', '');
    return true;
  }
  function drawProgress(frac) {
    const g = geometry, target = g.total * frac;
    let k = g.k;
    if (target < (g.segs[k - 1]?.end ?? 0)) { k = 0; g.doneText = ''; }   // el progreso retrocedió: se redibuja
    const parts = [];
    while (k < g.segs.length && g.segs[k].end <= target) parts.push(g.segs[k++].d);
    if (parts.length || k !== g.k) {
      g.doneText += parts.join('');
      g.k = k;
      done.setAttribute('d', g.doneText);
    }
    const s = g.segs[Math.min(k, g.segs.length - 1)];
    head.setAttribute('cx', s.a[0]);
    head.setAttribute('cy', s.a[1]);
  }

  function render() {
    const c = window.laserController?.current?.();
    if (!c) return;
    const active = ACTIVE.has(c.phase), p = progress(c);
    const live = c.phase === 'running' || c.phase === 'paused' || c.phase === 'starting';
    const showResult = matches(run, c) && run.ended && ['finished', 'stopped', 'failed'].includes(c.phase);

    // barra superior, visible en cualquier pantalla
    const barShown = p && (live || showResult);
    barRow.hidden = !barShown;
    if (barShown) {
      bar.value = Math.round((p.frac ?? 0) * 100);
      bar.toggleAttribute('data-unknown', p.frac == null);
      barEta.textContent = c.phase === 'finished' ? uiText`Terminó tras ${clock(p.elapsed)}`
        : c.phase === 'stopped' ? uiText`Detenido a los ${clock(p.elapsed)}`
        : p.frac == null ? uiText`Transcurrido ${clock(p.elapsed)}`
        : p.left >= 0 ? uiText`${bar.value} % · quedan ~${clock(p.left)} (estimado)` : uiText`${bar.value} % · tarda más de lo estimado (+${clock(-p.left)})`;
    }
    viewLink.hidden = !(active && c.phase !== 'preparing') || window.currentPage === 'diseno';

    // panel y mesa animada en Procesar
    const showPanel = active || (showResult && c.plan === window.currentDesignPlan(c.instance));
    panel.hidden = !showPanel;
    if (showPanel) {
      $('#job-phase').textContent = TITLES[c.phase] ?? uiText('Trabajo');
      const pct = p?.frac != null ? Math.round(p.frac * 100) : 0;
      $('#job-percent').textContent = p?.frac != null ? `${pct} %` : '—';
      $('#job-progress').value = pct;
      $('#job-elapsed').textContent = p ? clock(p.elapsed) : '—';
      $('#job-total').textContent = matches(run, c) && run.seconds ? clock(run.seconds) : '—';
      $('#job-eta').textContent = !p || p.left == null ? '—' : p.left >= 0 ? `~${clock(p.left)}` : uiText`+${clock(-p.left)} de más`;
    }
    const animate = showPanel && prepareGeometry(c);
    svg.toggleAttribute('hidden', !animate);
    if (animate) {
      preview.hidden = true;
      head.toggleAttribute('hidden', !(live && p?.frac != null && p.frac < 1));
      head.classList.toggle('paused', c.phase === 'paused');
      drawProgress(p?.frac ?? 0);
    } else if (geometry) {
      geometry = null;
      done.setAttribute('d', '');
      rest.setAttribute('d', '');
      if (preview.getAttribute('src')) preview.hidden = false;
    }
  }

  window.setInterval(() => { const c = window.laserController?.current?.(); if (c) { track(c); render(); } }, 500);
  window.addEventListener('laser-state', () => { const c = window.laserController?.current?.(); if (c) { track(c); render(); } });
  window.addEventListener('section', render);
}
