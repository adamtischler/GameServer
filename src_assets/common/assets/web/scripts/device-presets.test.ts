import assert from 'node:assert/strict';
import test from 'node:test';
import {
  applyDevicePreset,
  copyDeviceSettings,
  currentDevicePreset,
  devicePresets,
} from '../configs/devicePresets.ts';

const device = {
  name: 'Deck',
  allowSleep: false,
  permissions: 7,
  enableLegacyOrdering: true,
  allowClientCommands: true,
  doCommands: [{ command: 'mine' }],
  undoCommands: [],
  displayMode: '',
  displayOverrideEnabled: false,
  displaySelection: 'physical' as const,
  physicalOutputOverride: null,
  virtualDisplayMode: null,
  virtualDisplayLayout: null,
  hdrProfile: '',
  prefer10BitSdr: false,
  configOverrides: { max_bitrate: 50000 },
};

test('every preset is recognised after it is applied, and can be undone', () => {
  for (const { id } of devicePresets) {
    const applied = applyDevicePreset(device, id);
    assert.equal(currentDevicePreset(applied), id);
    assert.deepEqual(applyDevicePreset(applied, 'common'), device);
  }
});

test('presets keep unrelated settings and replace the previous preset', () => {
  const tv = applyDevicePreset({ ...device, prefer10BitSdr: true }, 'tv');
  assert.equal(tv.prefer10BitSdr, false);
  const phone = applyDevicePreset(tv, 'phone');
  assert.deepEqual(phone.configOverrides, { max_bitrate: 50000, dd_virtual_display_scale: 200 });
  assert.equal(phone.permissions, 7);
});

test('a device tuned by hand matches no preset', () => {
  assert.equal(currentDevicePreset({ ...device, displayMode: '1920x1080x60' }), null);
  // An empty choice from an older host means the same as none.
  assert.equal(currentDevicePreset({ ...device, physicalOutputOverride: '' }), 'common');
});

test('copying takes the picture but not the identity, and shares nothing', () => {
  const tv = applyDevicePreset(device, 'tv');
  const target = { ...device, name: 'Phone', permissions: 1, doCommands: [] };
  const copied = copyDeviceSettings(tv, target);
  assert.equal(currentDevicePreset(copied), 'tv');
  assert.equal(copied.name, 'Phone');
  assert.equal(copied.permissions, 1);
  assert.deepEqual(copied.doCommands, []);
  copied.configOverrides.max_bitrate = 1;
  assert.equal(tv.configOverrides.max_bitrate, 50000);
});
