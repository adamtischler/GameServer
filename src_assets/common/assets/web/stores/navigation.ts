// Which pages appear in the sidebar. A browser-local preference (like the theme), so each device can
// show as much or as little as its user wants. Hidden pages still open from their address.
import { computed, ref } from 'vue';
import { defineStore } from 'pinia';

import type { UiIconName } from '@/components/ui';

export type NavPlacement = 'show' | 'more' | 'hidden';
export type NavGroup = 'workspace' | 'monitor' | 'manage';
export type NavPreset = 'simple' | 'everything';

export interface NavPage {
  id: string;
  labelKey: string;
  descriptionKey: string;
  icon: UiIconName;
  to: string;
  group: NavGroup;
  /** Always in the sidebar, so nobody can lock themselves out of Home or Settings. */
  locked?: boolean;
  /** Placement in the default "Simple" preset. */
  simple: NavPlacement;
}

export const NAV_PAGES: readonly NavPage[] = [
  {
    id: 'overview',
    labelKey: 'ui.nav.overview',
    descriptionKey: 'ui.sidebar_prefs.pages.overview',
    icon: 'overview',
    to: '/',
    group: 'workspace',
    locked: true,
    simple: 'show',
  },
  {
    id: 'library',
    labelKey: 'ui.nav.library',
    descriptionKey: 'ui.sidebar_prefs.pages.library',
    icon: 'library',
    to: '/library',
    group: 'workspace',
    simple: 'show',
  },
  {
    id: 'devices',
    labelKey: 'ui.nav.devices',
    descriptionKey: 'ui.sidebar_prefs.pages.devices',
    icon: 'devices',
    to: '/devices',
    group: 'workspace',
    simple: 'show',
  },
  {
    id: 'browser_stream',
    labelKey: 'ui.nav.browser_stream',
    descriptionKey: 'ui.sidebar_prefs.pages.browser_stream',
    icon: 'play',
    to: '/stream',
    group: 'workspace',
    simple: 'more',
  },
  {
    id: 'stats',
    labelKey: 'ui.nav.stats',
    descriptionKey: 'ui.sidebar_prefs.pages.stats',
    icon: 'activity',
    to: '/stats',
    group: 'monitor',
    simple: 'more',
  },
  {
    id: 'logs',
    labelKey: 'ui.nav.logs',
    descriptionKey: 'ui.sidebar_prefs.pages.logs',
    icon: 'logs',
    to: '/logs',
    group: 'monitor',
    simple: 'more',
  },
  {
    id: 'settings',
    labelKey: 'ui.nav.settings',
    descriptionKey: 'ui.sidebar_prefs.pages.settings',
    icon: 'settings',
    to: '/settings',
    group: 'manage',
    locked: true,
    simple: 'show',
  },
  {
    id: 'integrations',
    labelKey: 'ui.nav.integrations',
    descriptionKey: 'ui.sidebar_prefs.pages.integrations',
    icon: 'integrations',
    to: '/integrations',
    group: 'manage',
    simple: 'more',
  },
  {
    id: 'api_tokens',
    labelKey: 'ui.nav.api_tokens',
    descriptionKey: 'ui.sidebar_prefs.pages.api_tokens',
    icon: 'key',
    to: '/api-tokens',
    group: 'manage',
    simple: 'more',
  },
  {
    id: 'maintenance',
    labelKey: 'ui.nav.maintenance',
    descriptionKey: 'ui.sidebar_prefs.pages.maintenance',
    icon: 'help',
    to: '/maintenance',
    group: 'manage',
    simple: 'more',
  },
];

export const NAV_GROUPS: readonly NavGroup[] = ['workspace', 'monitor', 'manage'];

const STORAGE_KEY = 'vibepollo.sidebar.v1';
const MORE_OPEN_KEY = 'vibepollo.sidebar.more-open';
const HOME_PERFORMANCE_KEY = 'vibepollo.home.performance';
const UPDATE_NOTICES_KEY = 'vibepollo.updates.notices';

export type NavPlacements = Record<string, NavPlacement>;

export function presetPlacements(preset: NavPreset): NavPlacements {
  return Object.fromEntries(
    NAV_PAGES.map((page) => [
      page.id,
      preset === 'everything' || page.locked ? 'show' : page.simple,
    ]),
  );
}

/** Which preset these placements equal, if any. */
export function matchingPreset(placements: NavPlacements): NavPreset | null {
  for (const preset of ['simple', 'everything'] as const) {
    const target = presetPlacements(preset);
    if (NAV_PAGES.every((page) => placements[page.id] === target[page.id])) return preset;
  }
  return null;
}

function isPlacement(value: unknown): value is NavPlacement {
  return value === 'show' || value === 'more' || value === 'hidden';
}

function readPlacements(): NavPlacements {
  const placements = presetPlacements('simple');
  try {
    const stored = JSON.parse(localStorage.getItem(STORAGE_KEY) ?? '{}') as Record<string, unknown>;
    for (const page of NAV_PAGES) {
      if (!page.locked && isPlacement(stored[page.id]))
        placements[page.id] = stored[page.id] as NavPlacement;
    }
  } catch {
    // A damaged preference falls back to the Simple preset.
  }
  return placements;
}

export const useNavigationStore = defineStore('navigation', () => {
  const placements = ref<NavPlacements>(readPlacements());
  const moreOpen = ref(localStorage.getItem(MORE_OPEN_KEY) === 'true');
  const customizeOpen = ref(false);
  // CPU/GPU/memory tiles on Home: off by default, most people never need them.
  const homePerformance = ref(localStorage.getItem(HOME_PERFORMANCE_KEY) === 'true');
  // The "new version" banner on every page; people who update on their own schedule can turn it off.
  const updateNotices = ref(localStorage.getItem(UPDATE_NOTICES_KEY) !== 'false');

  const shownPages = computed(() =>
    NAV_PAGES.filter((page) => placements.value[page.id] === 'show'),
  );
  const morePages = computed(() =>
    NAV_PAGES.filter((page) => placements.value[page.id] === 'more'),
  );
  const shownGroups = computed(() =>
    NAV_GROUPS.map((group) => ({
      group,
      pages: shownPages.value.filter((page) => page.group === group),
    })).filter((entry) => entry.pages.length > 0),
  );

  function save(next: NavPlacements): void {
    const clean: NavPlacements = presetPlacements('simple');
    for (const page of NAV_PAGES) {
      if (!page.locked && isPlacement(next[page.id])) clean[page.id] = next[page.id];
    }
    placements.value = clean;
    localStorage.setItem(STORAGE_KEY, JSON.stringify(clean));
  }

  function setHomePerformance(value: boolean): void {
    homePerformance.value = value;
    localStorage.setItem(HOME_PERFORMANCE_KEY, String(value));
  }

  function setUpdateNotices(value: boolean): void {
    updateNotices.value = value;
    localStorage.setItem(UPDATE_NOTICES_KEY, String(value));
  }

  function toggleMore(): void {
    moreOpen.value = !moreOpen.value;
    localStorage.setItem(MORE_OPEN_KEY, String(moreOpen.value));
  }

  return {
    placements,
    moreOpen,
    customizeOpen,
    homePerformance,
    updateNotices,
    shownPages,
    morePages,
    shownGroups,
    save,
    setHomePerformance,
    setUpdateNotices,
    toggleMore,
  };
});
