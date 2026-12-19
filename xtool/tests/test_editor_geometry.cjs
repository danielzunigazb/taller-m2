const assert = require('node:assert/strict');
const {readFileSync} = require('node:fs');
const {test} = require('node:test');
const vm = require('node:vm');

const scripts = readFileSync(`${__dirname}/../web/index.html`, 'utf8');
const context = vm.createContext({
  uiText: (text, ...values) => typeof text === 'string' ? text : String.raw({raw: text}, ...values),
});
for (const name of ['editor-geometry.js', 'editor-division.js']) {
  assert.ok(scripts.indexOf(`/${name}`) >= 0 && scripts.indexOf(`/${name}`) < scripts.indexOf('/editor.js'));
  vm.runInContext(readFileSync(`${__dirname}/../web/${name}`, 'utf8'), context, {filename: name});
}
assert.ok(scripts.indexOf('/editor-geometry.js') < scripts.indexOf('/editor-division.js'));
const {editorGeometry: geometry, editorDivision: division} = vm.runInContext('({editorGeometry, editorDivision})', context);

test('rotated and reflected project shapes retain their outline when converted to nodes', () => {
  const shape = {type: 'rect', x: 40, y: 80, w: 60, h: 20, rot: 30, fx: true};
  const original = geometry.worldSubs(shape)[0].pts;
  geometry.commitNodes(shape, geometry.nodesFromShape(shape));
  assert.equal(shape.type, 'path');
  assert.equal(shape.rot, 0);
  const updated = geometry.worldSubs(shape)[0];
  assert.equal(updated.closed, true);
  assert.equal(updated.pts.length, original.length);
  for (const [i, [x, y]] of updated.pts.entries()) {
    assert.ok(Math.hypot(x - original[i][0], y - original[i][1]) < 0.000001);
  }
});

test('shared cuts follow the mask and extensions cannot leave the work area', () => {
  const corners = [[70, 30], [110, 60], [80, 100], [40, 70]];
  const region = {x: 0, y: 0, w: 50, h: 50, corners};
  const options = {cols: 2, rows: 2, margin: 0, mode: 'lines', border: false, extension: 5};
  const layout = division.divisionLayout(region, options, {w: 432, h: 339});
  assert.equal(layout.count, 4);
  assert.equal(layout.shapes.length, 2);
  assert.deepEqual(structuredClone(layout.shapes[0].a), [93, 41]);
  assert.deepEqual(structuredClone(layout.shapes[0].b), [57, 89]);
  assert.equal(layout.overhangs.length, 4);
  assert.match(division.divisionLayout(region, {...options, extension: 100}, {w: 432, h: 339}).error, /se sale de la mesa/);
});
