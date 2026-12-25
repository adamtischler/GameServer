// Ready-made picture settings for a paired device, and copying them between
// devices. A name, permissions and commands always belong to one device.
import type { ClientDeviceDraft } from '@/components/devices/ClientSettingsEditor.vue';

export type DevicePresetId = 'common' | 'tv' | 'handheld' | 'phone' | 'laptop';

const SCALE = 'dd_virtual_display_scale';
const HDR = 'dd_hdr_option';

interface DevicePreset {
  id: DevicePresetId;
  /** Settings this device overrides; the other preset keys follow the host. */
  overrides: Record<string, unknown>;
}

// -1 lets the host choose a text size from the resolution.
export const devicePresets: DevicePreset[] = [
  { id: 'common', overrides: {} },
  { id: 'tv', overrides: { [SCALE]: -1, [HDR]: 'auto' } },
  { id: 'handheld', overrides: { [SCALE]: 125 } },
  { id: 'phone', overrides: { [SCALE]: 200 } },
  { id: 'laptop', overrides: { [SCALE]: -1 } },
];

const presetKeys = [SCALE, HDR];

type Picture = Pick<
  ClientDeviceDraft,
  | 'displayMode'
  | 'displayOverrideEnabled'
  | 'displaySelection'
  | 'physicalOutputOverride'
  | 'virtualDisplayMode'
  | 'virtualDisplayLayout'
>;

function presetPicture(id: DevicePresetId): Picture {
  const own = id !== 'common';
  return {
    displayMode: '',
    displayOverrideEnabled: own,
    displaySelection: own ? 'virtual' : 'physical',
    physicalOutputOverride: null,
    virtualDisplayMode: own ? 'per_client' : null,
    virtualDisplayLayout: own ? 'exclusive' : null,
  };
}

export function applyDevicePreset(draft: ClientDeviceDraft, id: DevicePresetId): ClientDeviceDraft {
  const preset = devicePresets.find((item) => item.id === id) ?? devicePresets[0];
  const configOverrides = { ...draft.configOverrides };
  for (const key of presetKeys) delete configOverrides[key];
  Object.assign(configOverrides, preset.overrides);
  const next = { ...draft, ...presetPicture(preset.id), configOverrides };
  // This choice replaces an HDR picture, which is what a TV is chosen for.
  if (preset.id === 'tv') next.prefer10BitSdr = false;
  return next;
}

/** The preset a device currently matches, or null when it was tuned by hand. */
export function currentDevicePreset(draft: ClientDeviceDraft): DevicePresetId | null {
  const match = devicePresets.find(({ id, overrides }) => {
    if (id === 'tv' && draft.prefer10BitSdr) return false;
    const picture = presetPicture(id);
    return (
      (Object.keys(picture) as Array<keyof Picture>).every(
        (key) => (draft[key] || null) === (picture[key] || null),
      ) &&
      presetKeys.every(
        (key) => String(draft.configOverrides[key] ?? '') === String(overrides[key] ?? ''),
      )
    );
  });
  return match?.id ?? null;
}

export function copyDeviceSettings(
  from: ClientDeviceDraft,
  to: ClientDeviceDraft,
): ClientDeviceDraft {
  return {
    ...to,
    displayMode: from.displayMode,
    displayOverrideEnabled: from.displayOverrideEnabled,
    displaySelection: from.displaySelection,
    physicalOutputOverride: from.physicalOutputOverride,
    virtualDisplayMode: from.virtualDisplayMode,
    virtualDisplayLayout: from.virtualDisplayLayout,
    hdrProfile: from.hdrProfile,
    prefer10BitSdr: from.prefer10BitSdr,
    requestedResolutionOnly: from.requestedResolutionOnly,
    configOverrides: JSON.parse(JSON.stringify(from.configOverrides ?? {})),
  };
}
