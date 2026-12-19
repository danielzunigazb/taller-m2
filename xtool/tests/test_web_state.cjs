const assert = require('node:assert/strict');
const {randomUUID} = require('node:crypto');
const {readFileSync} = require('node:fs');
const {test} = require('node:test');
const vm = require('node:vm');

const uiText = (text, ...values) => typeof text === 'string' ? text : String.raw({raw: text}, ...values);

function browser(file, setup) {
  const elements = new Map();
  const events = new Map();
  const element = () => ({
    addEventListener(type, action) { this[type] = action; },
    append(...children) { this.children = children; },
    replaceChildren(...children) { this.children = children; },
    querySelector() { return this.children?.[0]; },
    getAttribute() { return null; },
    classList: {add() {}, toggle() {}},
    setAttribute() {},
    toggleAttribute(key, enabled) { this[key] = enabled; },
  });
  const $ = (selector) => {
    if (!elements.has(selector)) elements.set(selector, element());
    return elements.get(selector);
  };
  const window = {
    addEventListener(type, action) { events.set(type, action); },
    dispatchEvent(event) { events.get(event.type)?.(event); },
    setInterval(action) { this.poll = action; },
  };
  const context = {$, uiText, window, Event, document: {createElement: element}};
  setup(context);
  vm.runInNewContext(readFileSync(`${__dirname}/../web/${file}`, 'utf8'), context, {filename: file});
  return {...context, events};
}

function projectStorage() {
  const docs = new Map([['doc:a', {objs: ['A']}], ['doc:b', {objs: ['B']}]]);
  const storage = new Map([['m2.projects.v2', JSON.stringify([
    {id: 'a', name: 'A', updated: 1}, {id: 'b', name: 'B', updated: 2},
  ])]]);
  let queue = Promise.resolve();
  const shared = {docs, storage, fail: false, indexedDB: {open() {
    const request = {result: {transaction() {
      const actions = [];
      let aborted = false;
      const transaction = {abort() { aborted = true; }, objectStore: () => ({
        get: (key) => request(() => staged.get(key)),
        put: (value, key) => request(() => {
          if (shared.fail) transaction.abort();
          staged.set(key, structuredClone(value));
        }),
        delete: (key) => request(() => staged.delete(key)),
      })};
      let staged;
      function request(operation) {
        const result = {};
        actions.push(() => {
          result.result = structuredClone(operation());
          result.onsuccess?.();
        });
        return result;
      }
      queue = queue.then(() => {
        staged = new Map(docs);
        while (actions.length && !aborted) actions.shift()();
        if (aborted) transaction.onabort();
        else {
          for (const key of docs.keys()) if (!staged.has(key)) docs.delete(key);
          for (const [key, value] of staged) docs.set(key, value);
          transaction.oncomplete();
        }
      });
      return transaction;
    }}};
    queueMicrotask(() => request.onsuccess());
    return request;
  }}};
  return shared;
}

async function projectsTab({indexedDB, storage}) {
  let save, timer, doc;
  const alerts = [];
  const {$, events, window} = browser('proyectos.js', (context) => {
    Object.assign(context, {
      indexedDB, structuredClone, crypto: {randomUUID}, uiLanguage: 'es', confirm: () => true,
      localStorage: {getItem: (key) => storage.get(key), setItem: (key, value) => storage.set(key, value)},
      location: {hash: '#inicio'},
      alert: (text) => alerts.push(text),
      setTimeout: (action) => { timer = action; return 1; },
      clearTimeout: () => { timer = null; },
    });
    context.window.editor = {
      onSave(action) { save = action; },
      setDoc(value) { doc = value; },
      getDoc() { return doc; },
    };
  });
  await new Promise(setImmediate);
  const open = (name) => $('#recent-list').children.find((row) =>
    row.children[0].children[0].textContent === name).children[0].click();
  const remove = (name) => $('#recent-list').children.find((row) =>
    row.children[0].children[0].textContent === name).children[1].click();
  const names = () => Array.from($('#recent-list').children, (row) => row.children[0].children[0].textContent).sort();
  return {$, events, open, remove, names, alerts, window, doc: () => doc, save: () => save(), flush: () => timer()};
}

test('autosave failure keeps the edited project open and a retry saves it', async () => {
  const shared = projectStorage();
  const {docs, storage} = shared;
  const {$, events, open, alerts, doc, save, flush} = await projectsTab(shared);
  await open('A');
  doc().objs.push('edit');
  save();
  shared.fail = true;
  await flush();
  assert.match($('#project-state').textContent, /No se pudo guardar/);
  await open('B');
  assert.equal(storage.get('m2.active.v2'), 'a');
  assert.deepEqual(doc().objs, ['A', 'edit']);
  assert.match(alerts.at(-1), /No se pudo guardar/);
  let warned = false;
  events.get('beforeunload')({preventDefault() { warned = true; }});
  assert.equal(warned, true);

  shared.fail = false;
  await open('B');
  assert.equal(storage.get('m2.active.v2'), 'b');
  assert.deepEqual(docs.get('doc:a').objs, ['A', 'edit']);
  assert.deepEqual(doc().objs, ['B']);
});

test('tabs save against the live index and cannot restore or overwrite another tab’s changes', async () => {
  const shared = projectStorage();
  const first = await projectsTab(shared), second = await projectsTab(shared);
  await second.open('A');
  const project = await first.window.addProject('C', {objs: ['C']});
  second.doc().objs.push('second');
  second.save();
  assert.equal(await second.flush(), true);
  assert.deepEqual(second.names(), ['A', 'B', 'C']);
  assert.deepEqual(shared.docs.get(`doc:${project.id}`), {objs: ['C']});
  await first.events.get('focus')();
  await first.open('A');
  await first.remove('B');
  await first.remove('A');
  second.doc().objs.push('unsaved');
  second.save();
  assert.equal(await second.flush(), false);
  assert.match(second.$('#project-state').textContent, /otra pestaña/);
  assert.equal(shared.docs.has('doc:a'), false);
  assert.deepEqual(second.doc().objs, ['A', 'second', 'unsaved']);
  await second.events.get('focus')();
  assert.deepEqual(second.names(), ['C']);
});

test('editing the same project in two tabs preserves the first committed edit', async () => {
  const shared = projectStorage();
  const first = await projectsTab(shared), second = await projectsTab(shared);
  await first.open('A');
  await second.open('A');
  first.doc().objs.push('first');
  second.doc().objs.push('second');
  first.save();
  second.save();
  assert.deepEqual(await Promise.all([first.flush(), second.flush()]), [true, false]);
  assert.deepEqual(shared.docs.get('doc:a'), {objs: ['A', 'first']});
  assert.deepEqual(second.doc().objs, ['A', 'second']);
});

test('switching phases clears the old file immediately and ignores a failed superseded load', async () => {
  const images = [];
  let invalidations = 0, errors = 0;
  const options = [10, 20].map((power) => ({type: 'image', src: String(power), op: {mode: 'engrave', power}}));
  const {$, events} = browser('procesar.js', (context) => {
    const {window, $} = context;
    const canvas = {getContext: () => ({fillRect() {}, scale() {}, translate() {}, rotate() {}})};
    const create = context.document.createElement;
    context.document.createElement = (type) => type === 'canvas' ? canvas : create(type);
    context.Image = class { set src(value) { images.push([value, this]); } };
    window.currentPage = 'diseno';
    window.reportDesignPhaseError = () => { errors++; };
    window.editor = {helpers: {st: {objs: options}, isBitmap: () => true, isVector: () => false,
      bounds: () => ({x: 20, y: 20, w: 20, h: 20}), OPS: {engrave: 'Grabar'}}};
    $('#design-phase').value = '0';
    const file = $('#design-file');
    file.value = 'old';
    file.dispatchEvent = () => { invalidations++; };
  });
  events.get('section')();
  assert.equal($('#design-file').value, '');
  assert.equal(invalidations, 1);
  $('#design-phase').value = '1';
  $('#design-phase').change();
  assert.equal(invalidations, 2);
  images[0][1].onerror();
  await new Promise(setImmediate);
  assert.equal(errors, 0);
  images[1][1].onerror();
  await new Promise(setImmediate);
  assert.equal(errors, 1);
  assert.equal($('#design-file').value, '');
});

test('a restarted server cannot reuse the previous job time or preview', () => {
  const startedAt = Date.now() - 1000;
  let stored = JSON.stringify({instance: 'first', plan: '1', seconds: 120, startedAt, pausedMs: 0});
  let status = {phase: 'idle'};
  const {$, window} = browser('trabajo.js', (context) => {
    context.localStorage = {getItem: () => stored, setItem: (_, value) => { stored = value; }};
    context.window.laserController = {current: () => status};
    context.window.currentDesignPlan = () => '';
    context.window.jobPlan = {instance: 'first', plan: '1', seconds: 120, svg: 'M0 0L1 1'};
  });
  window.poll();
  status = {instance: 'first', plan: '1', phase: 'running'};
  window.poll();
  assert.equal($('#job-total').textContent, '2:00');
  assert.equal(JSON.parse(stored).startedAt, startedAt);
  assert.equal($('#job-svg').hidden, false);

  status = {instance: 'second', plan: '1', phase: 'preparing'};
  window.poll();
  assert.equal($('#job-total').textContent, '—');
  assert.equal($('#job-svg').hidden, true);
  assert.equal(JSON.parse(stored).instance, 'second');
  assert.equal(JSON.parse(stored).seconds, null);
});
