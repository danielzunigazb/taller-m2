const assert = require('node:assert/strict');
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

test('autosave failure keeps the edited project open and a retry saves it', async () => {
  const docs = new Map([['doc:a', {objs: ['A']}], ['doc:b', {objs: ['B']}]]);
  const storage = new Map([['m2.projects.v2', JSON.stringify([
    {id: 'a', name: 'A', updated: 1}, {id: 'b', name: 'B', updated: 2},
  ])]]);
  let fail = false, save, timer, doc;
  const alerts = [];
  const {$, events} = browser('proyectos.js', (context) => {
    const db = {transaction() {
      const transaction = {
        objectStore: () => ({
          get: (key) => request(() => structuredClone(docs.get(key))),
          put: (value, key) => request(() => {
            docs.set(key, structuredClone(value));
            return key;
          }, fail),
        }),
      };
      function request(operation, abort = false) {
        const result = {};
        queueMicrotask(() => {
          if (abort) transaction.onabort();
          else { result.result = operation(); transaction.oncomplete(); }
        });
        return result;
      }
      return transaction;
    }};
    Object.assign(context, {
      uiLanguage: 'es',
      indexedDB: {open() {
        const request = {result: db};
        queueMicrotask(() => request.onsuccess());
        return request;
      }},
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
  const open = (name) => $('#recent-list').children.find((row) =>
    row.children[0].children[0].textContent === name).children[0].click();
  await open('A');
  doc.objs.push('edit');
  save();
  fail = true;
  await timer();
  assert.match($('#project-state').textContent, /No se pudo guardar/);
  await open('B');
  assert.equal(storage.get('m2.active.v2'), 'a');
  assert.deepEqual(doc.objs, ['A', 'edit']);
  assert.match(alerts.at(-1), /No se pudo guardar/);
  let warned = false;
  events.get('beforeunload')({preventDefault() { warned = true; }});
  assert.equal(warned, true);

  fail = false;
  await open('B');
  assert.equal(storage.get('m2.active.v2'), 'b');
  assert.deepEqual(docs.get('doc:a').objs, ['A', 'edit']);
  assert.deepEqual(doc.objs, ['B']);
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
