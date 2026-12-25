import assert from 'node:assert/strict';
import test from 'node:test';
import { heldCommands, nextInDirection } from '../utils/homeNavigation.ts';

const box = (left: number, top: number) => ({ left, top, right: left + 90, bottom: top + 90 });
// Three covers above a row of two.
const grid = [box(0, 0), box(100, 0), box(200, 0), box(0, 100), box(100, 100)];

test('focus moves to the neighbour and stops at the edges', () => {
  assert.equal(nextInDirection(grid, 0, 'right'), 1);
  assert.equal(nextInDirection(grid, 1, 'down'), 4);
  assert.equal(nextInDirection(grid, 4, 'left'), 3);
  assert.equal(nextInDirection(grid, 0, 'left'), -1);
  assert.equal(nextInDirection(grid, 4, 'right'), -1);
});

test('moving down onto a shorter row finds its nearest cover', () => {
  assert.equal(nextInDirection(grid, 2, 'down'), 4);
});

test('buttons and the left stick become commands', () => {
  const buttons = Array.from({ length: 17 }, (_, index) => ({ pressed: index === 0 }));
  assert.deepEqual([...heldCommands([null, { buttons, axes: [0, 0] }])], ['select']);
  assert.deepEqual([...heldCommands([{ buttons: [], axes: [0.9, 0.1] }])], ['right']);
  assert.deepEqual([...heldCommands([{ buttons: [], axes: [0.2, 0.1] }])], []);
});
