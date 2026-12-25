// The short list of choices most people need. Each one turns a plain yes/no
// question into the underlying host settings, which stay available in full
// under advanced settings.

export type SimpleSettingId =
  | 'start_home'
  | 'match_screen'
  | 'private_screen'
  | 'hdr'
  | 'smooth_motion'
  | 'sound'
  | 'controller'
  | 'steam_library'
  | 'steam_collections'
  | 'xbox_library'
  | 'play_away';

export type SettingValues = Record<string, unknown>;

export interface SimpleSetting {
  id: SimpleSettingId;
  /** Host settings this choice reads and writes. */
  keys: string[];
  recommended: boolean;
  platforms?: string[];
  isOn: (values: SettingValues) => boolean;
  patch: (on: boolean, values: SettingValues) => SettingValues;
  /** Hidden while another choice makes it meaningless. */
  availableWhen?: (values: SettingValues) => boolean;
  needsVirtualDisplay?: boolean;
  warnWhenOn?: boolean;
}

export interface SimpleSettingGroup {
  id: 'games' | 'picture' | 'sound_controls' | 'access';
  settings: SimpleSetting[];
}

export const SETTINGS_LEVEL_STORAGE_KEY = 'vibepollo.settings.level';
export type SettingsLevel = 'simple' | 'advanced';

export function parseSettingsLevel(value: unknown): SettingsLevel {
  return value === 'advanced' ? 'advanced' : 'simple';
}

function enabled(value: unknown): boolean {
  if (typeof value === 'boolean') return value;
  return ['1', 'true', 'yes', 'on', 'enabled'].includes(String(value ?? '').toLowerCase());
}

const toggle = (
  id: SimpleSettingId,
  key: string,
  recommended: boolean,
  extra: Partial<SimpleSetting> = {},
): SimpleSetting => ({
  id,
  keys: [key],
  recommended,
  isOn: (values) => enabled(values[key]),
  patch: (on) => ({ [key]: on }),
  ...extra,
});

const usesVirtualDisplay = (values: SettingValues): boolean =>
  String(values.virtual_display_mode ?? 'per_client') !== 'disabled';

export const simpleSettingGroups: SimpleSettingGroup[] = [
  {
    id: 'games',
    settings: [
      {
        id: 'start_home',
        keys: ['home_mode'],
        recommended: true,
        platforms: ['windows', 'linux'],
        isOn: (values) => String(values.home_mode ?? 'only') !== 'off',
        // "first" is an advanced variation of on, so only write when it changes.
        patch: (on, values) => {
          const mode = String(values.home_mode ?? 'only');
          if (on) return { home_mode: mode === 'off' ? 'only' : mode };
          return { home_mode: 'off' };
        },
      },
      {
        id: 'steam_library',
        keys: ['steam_enabled', 'steam_auto_sync', 'steam_sync_all_installed'],
        recommended: true,
        platforms: ['windows', 'linux'],
        isOn: (values) => enabled(values.steam_enabled) && enabled(values.steam_auto_sync),
        // Turning it on means every installed game; a list limited to recent
        // games is still shown as on and stays as the user set it.
        patch: (on) =>
          on
            ? { steam_enabled: true, steam_auto_sync: true, steam_sync_all_installed: true }
            : { steam_auto_sync: false },
      },
      toggle('steam_collections', 'steam_sync_collections', true, {
        platforms: ['windows', 'linux'],
        availableWhen: (values) => enabled(values.steam_enabled) && enabled(values.steam_auto_sync),
      }),
      {
        id: 'xbox_library',
        keys: ['xbox_enabled', 'xbox_auto_sync'],
        recommended: true,
        platforms: ['windows'],
        isOn: (values) => enabled(values.xbox_enabled) && enabled(values.xbox_auto_sync),
        patch: (on) =>
          on ? { xbox_enabled: true, xbox_auto_sync: true } : { xbox_enabled: false },
      },
    ],
  },
  {
    id: 'picture',
    settings: [
      {
        id: 'match_screen',
        keys: ['virtual_display_mode'],
        recommended: true,
        platforms: ['windows', 'linux'],
        needsVirtualDisplay: true,
        isOn: usesVirtualDisplay,
        patch: (on, values) => {
          if (!on) return { virtual_display_mode: 'disabled' };
          return usesVirtualDisplay(values)
            ? { virtual_display_mode: values.virtual_display_mode ?? 'per_client' }
            : { virtual_display_mode: 'per_client' };
        },
      },
      {
        id: 'private_screen',
        keys: ['virtual_display_layout'],
        recommended: true,
        platforms: ['windows', 'linux'],
        needsVirtualDisplay: true,
        availableWhen: usesVirtualDisplay,
        isOn: (values) => String(values.virtual_display_layout ?? 'exclusive') === 'exclusive',
        patch: (on, values) => {
          const layout = String(values.virtual_display_layout ?? 'exclusive');
          if (on) return { virtual_display_layout: 'exclusive' };
          return {
            virtual_display_layout: layout === 'exclusive' ? 'extended_primary' : layout,
          };
        },
      },
      {
        id: 'hdr',
        keys: ['dd_hdr_option', 'dd_hdr_request_override'],
        recommended: true,
        platforms: ['windows', 'linux'],
        isOn: (values) =>
          String(values.dd_hdr_option ?? 'auto') !== 'disabled' &&
          String(values.dd_hdr_request_override ?? 'auto') !== 'force_off',
        patch: (on, values) => {
          if (!on) return { dd_hdr_option: 'disabled' };
          return String(values.dd_hdr_request_override ?? 'auto') === 'force_off'
            ? { dd_hdr_option: 'auto', dd_hdr_request_override: 'auto' }
            : { dd_hdr_option: 'auto' };
        },
      },
      {
        id: 'smooth_motion',
        keys: ['frame_limiter_auto_virtual_framegen'],
        recommended: true,
        platforms: ['windows', 'linux'],
        needsVirtualDisplay: true,
        availableWhen: usesVirtualDisplay,
        isOn: (values) =>
          String(values.frame_limiter_auto_virtual_framegen ?? 'enabled') !== 'disabled',
        patch: (on, values) => {
          if (!on) return { frame_limiter_auto_virtual_framegen: 'disabled' };
          const current = String(values.frame_limiter_auto_virtual_framegen ?? 'enabled');
          return {
            frame_limiter_auto_virtual_framegen: current === 'disabled' ? 'enabled' : current,
          };
        },
      },
    ],
  },
  {
    id: 'sound_controls',
    settings: [toggle('sound', 'stream_audio', true), toggle('controller', 'controller', true)],
  },
  {
    id: 'access',
    settings: [toggle('play_away', 'upnp', false, { warnWhenOn: true })],
  },
];

export const simpleSettings: SimpleSetting[] = simpleSettingGroups.flatMap(
  (group) => group.settings,
);

export function simpleSettingAvailable(
  setting: SimpleSetting,
  platform: string,
  values: SettingValues,
): boolean {
  const normalized = platform.toLowerCase();
  // An unknown platform means host details could not be loaded; show the choice
  // rather than hiding it.
  if (setting.platforms && normalized && !setting.platforms.some((id) => normalized.includes(id)))
    return false;
  return setting.availableWhen?.(values) ?? true;
}

/** Changes needed to bring every available choice to its recommended state. */
export function recommendedPatch(
  platform: string,
  values: SettingValues,
  virtualDisplayUsable: boolean,
): SettingValues {
  const next = { ...values };
  const patch: SettingValues = {};
  for (const setting of simpleSettings) {
    if (!simpleSettingAvailable(setting, platform, next)) continue;
    if (setting.needsVirtualDisplay && !virtualDisplayUsable) continue;
    if (setting.isOn(next) === setting.recommended) continue;
    const change = setting.patch(setting.recommended, next);
    Object.assign(next, change);
    Object.assign(patch, change);
  }
  return patch;
}
