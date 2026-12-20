import { apiGet, apiPatch, apiPost } from '@/api/client';
import type { AppRecord } from '@/services/apps';

/** Game stores whose installed games the host can keep in the library automatically. */
export type LibrarySourceId = 'steam' | 'xbox';

export interface SourceExclusion {
  id: string;
  name: string;
}

export interface SourceStatus {
  id: LibrarySourceId;
  available: boolean;
  enabled: boolean;
  autoSync: boolean;
  /** Steam only: false means the host syncs only recently played games. */
  allInstalled: boolean;
  installedCount: number;
  exclusions: SourceExclusion[];
}

export interface SourceGame {
  /** What the source's exclusion list matches on: the Steam app id or the Xbox AUMID. */
  id: string;
  name: string;
  /** Picture to show while choosing games; empty when the source has none to serve. */
  artwork: string;
  excluded: boolean;
}

interface RawStatus {
  available?: boolean;
  enabled?: boolean;
  auto_sync?: boolean;
  sync_all_installed?: boolean;
  game_count?: number;
  importable_game_count?: number;
  tool_game_count?: number;
  exclude_games?: Array<{ id?: string; name?: string } | string>;
}

interface RawGame {
  appid?: number | string;
  aumid?: string;
  name?: string;
  excluded?: boolean;
  filtered?: boolean;
  installed?: boolean;
  has_logo?: boolean;
}

export const SOURCE_NAMES: Record<LibrarySourceId, string> = { steam: 'Steam', xbox: 'Xbox' };

function normalizeExclusions(raw: RawStatus['exclude_games']): SourceExclusion[] {
  if (!Array.isArray(raw)) return [];
  return raw
    .map((entry) =>
      typeof entry === 'string'
        ? { id: entry, name: '' }
        : { id: String(entry?.id ?? ''), name: String(entry?.name ?? '') },
    )
    .filter((entry) => entry.id || entry.name);
}

export async function fetchSourceStatus(id: LibrarySourceId): Promise<SourceStatus> {
  const raw = await apiGet<RawStatus>(`/api/${id}/status`);
  const total = Number(raw.game_count ?? 0);
  const tools = Number(raw.tool_game_count ?? 0);
  return {
    id,
    available: raw.available !== false,
    enabled: raw.enabled !== false,
    autoSync: raw.auto_sync === true,
    allInstalled: id === 'xbox' || raw.sync_all_installed === true,
    installedCount: Math.max(0, total - tools),
    exclusions: normalizeExclusions(raw.exclude_games),
  };
}

export async function fetchSourceGames(id: LibrarySourceId): Promise<SourceGame[]> {
  const raw = await apiGet<{ games?: RawGame[] }>(`/api/${id}/games`);
  const games = Array.isArray(raw.games) ? raw.games : [];
  if (id === 'xbox') {
    return games
      .filter((game) => typeof game.aumid === 'string' && game.aumid)
      .map((game) => ({
        id: game.aumid!,
        name: game.name || game.aumid!,
        artwork: game.has_logo ? `/api/xbox/logo?aumid=${encodeURIComponent(game.aumid!)}` : '',
        excluded: game.excluded === true,
      }));
  }
  return games
    .filter(
      (game) => game.installed !== false && game.filtered !== true && game.appid !== undefined,
    )
    .map((game) => ({
      id: String(game.appid),
      name: game.name || `Steam app ${game.appid}`,
      artwork: '',
      excluded: game.excluded === true,
    }));
}

/**
 * Turning a source on means "every installed game, minus the ones you removed": Steam is switched
 * from its recently-played default to all installed games.
 */
export async function setSourceAutoSync(id: LibrarySourceId, on: boolean): Promise<void> {
  if (id === 'steam') {
    await apiPatch(
      '/api/config',
      on
        ? { steam_enabled: true, steam_auto_sync: true, steam_sync_all_installed: true }
        : { steam_auto_sync: false },
    );
  } else {
    await apiPatch(
      '/api/config',
      on ? { xbox_enabled: true, xbox_auto_sync: true } : { xbox_auto_sync: false },
    );
  }
  if (on) await syncSource(id);
}

export async function saveSourceExclusions(
  id: LibrarySourceId,
  exclusions: SourceExclusion[],
): Promise<void> {
  // An empty list clears the setting (the config API removes keys sent as empty strings).
  await apiPatch('/api/config', { [`${id}_exclude_games`]: exclusions.length ? exclusions : '' });
}

/**
 * Saves which installed games stay out of the library and applies it now. The source is switched on
 * (and Steam widened from recently played to every installed game) so the choice is exactly what
 * gets synced; keepInSync decides whether later installs and uninstalls follow automatically.
 */
export async function applySourceChoice(
  id: LibrarySourceId,
  exclusions: SourceExclusion[],
  keepInSync: boolean,
): Promise<void> {
  const excluded = exclusions.length ? exclusions : '';
  await apiPatch(
    '/api/config',
    id === 'steam'
      ? {
          steam_enabled: true,
          steam_sync_all_installed: true,
          steam_auto_sync: keepInSync,
          steam_exclude_games: excluded,
        }
      : { xbox_enabled: true, xbox_auto_sync: keepInSync, xbox_exclude_games: excluded },
  );
  await syncSource(id);
}

export async function syncSource(id: LibrarySourceId): Promise<void> {
  await apiPost(`/api/${id}/force_sync`, {});
}

/** The source a library entry came from and the id its exclusion list uses, when it was synced. */
export function syncedSource(app: AppRecord): { id: LibrarySourceId; gameId: string } | null {
  if (
    app['xbox-managed'] === 'auto' &&
    typeof app['xbox-aumid'] === 'string' &&
    app['xbox-aumid']
  ) {
    return { id: 'xbox', gameId: app['xbox-aumid'] };
  }
  if (app['steam-managed'] === 'auto' && typeof app['steam-id'] === 'string' && app['steam-id']) {
    return { id: 'steam', gameId: app['steam-id'] };
  }
  return null;
}

/** Remembers that the user removed a synced game, so the next sync does not add it back. */
export async function excludeFromSource(
  id: LibrarySourceId,
  gameId: string,
  name: string,
): Promise<void> {
  const status = await fetchSourceStatus(id);
  if (status.exclusions.some((entry) => entry.id.toLowerCase() === gameId.toLowerCase())) return;
  await saveSourceExclusions(id, [...status.exclusions, { id: gameId, name }]);
}
