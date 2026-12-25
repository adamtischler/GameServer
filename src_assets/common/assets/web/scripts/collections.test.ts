import assert from 'node:assert/strict';
import test from 'node:test';
import { allCollections, membership, membershipChanges } from '../utils/collections.ts';

const apps = [
  { uuid: 'a', collections: ['Couch'], 'steam-collections': ['RPG'] },
  { uuid: 'b', 'steam-collections': ['RPG', 'Couch'] },
  { uuid: 'c', collections: 'broken' },
];

test('collections from both sources are listed once, in order', () => {
  assert.deepEqual(allCollections(apps), ['Couch', 'RPG']);
  assert.equal(membership(apps, 'Couch'), 'some');
  assert.equal(membership([apps[0]], 'Couch'), 'all');
  assert.equal(membership(apps, 'RPG'), 'none');
});

test('only applications that change are sent', () => {
  assert.deepEqual(membershipChanges(apps, new Map([['Couch', true]])), { c: ['Couch'] });
  assert.deepEqual(membershipChanges(apps, new Map([['Couch', false]])), { a: [] });
  assert.deepEqual(membershipChanges(apps, new Map()), {});
});
