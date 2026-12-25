import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
import { settingsCategories, settingsDefaults } from '../configs/settingsSchema.ts';
import {
  parseSettingsLevel,
  recommendedPatch,
  simpleSettingAvailable,
  simpleSettings,
} from '../configs/simpleSettings.ts';

const strings = (file: string) =>
  JSON.parse(fs.readFileSync(new URL(`../public/assets/locale/${file}`, import.meta.url), 'utf8'));
const locales = [strings('en.json'), strings('ui/en.json')];
const text = (key: string) =>
  locales.some((locale) => key.split('.').reduce((node, part) => node?.[part], locale));

test('each simple choice reads back what it writes, within its own settings', () => {
  for (const setting of simpleSettings) {
    for (const on of [true, false]) {
      const patch = setting.patch(on, settingsDefaults);
      assert.equal(setting.isOn({ ...settingsDefaults, ...patch }), on, setting.id);
      assert.deepEqual(
        Object.keys(patch).filter((key) => !setting.keys.includes(key)),
        [],
        setting.id,
      );
    }
  }
});

test('recommended settings leave nothing further to change', () => {
  for (const platform of ['windows', 'linux', 'macos']) {
    const values = { ...settingsDefaults, virtual_display_mode: 'disabled', stream_audio: false };
    const next = { ...values, ...recommendedPatch(platform, values, true) };
    assert.deepEqual(recommendedPatch(platform, next, true), {});
  }
  const patch = recommendedPatch('windows', { virtual_display_mode: 'disabled' }, false);
  assert.equal('virtual_display_mode' in patch, false);
});

test('choices a platform cannot use are hidden', () => {
  const xbox = simpleSettings.find(({ id }) => id === 'xbox_library')!;
  assert.equal(simpleSettingAvailable(xbox, 'windows', {}), true);
  assert.equal(simpleSettingAvailable(xbox, 'linux', {}), false);
  assert.equal(parseSettingsLevel('anything'), 'simple');
});

test('every setting explains itself', () => {
  const missing = settingsCategories
    .flatMap(({ groups }) => groups.flatMap(({ fields }) => fields))
    .filter(
      ({ key, descriptionKey }) =>
        ![
          ...(descriptionKey ? [descriptionKey] : []),
          ...['', '_windows', '_linux'].flatMap((os) => [
            `config.${key}_desc${os}`,
            `ui.settings.fields.${key}.description${os}`,
          ]),
        ].some(text),
    )
    .map(({ key }) => key);
  assert.deepEqual(missing, []);
});
