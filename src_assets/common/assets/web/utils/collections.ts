// Library collections: the user's own, plus those mirrored from Steam.

type AppLike = Record<string, unknown>;

export const MAX_COLLECTION_NAME = 100;

function names(value: unknown): string[] {
  return Array.isArray(value)
    ? value.filter((item): item is string => typeof item === 'string' && Boolean(item.trim()))
    : [];
}

export const ownCollections = (app: AppLike): string[] => names(app.collections);
export const steamCollections = (app: AppLike): string[] => names(app['steam-collections']);

export function appCollections(app: AppLike): string[] {
  return [...new Set([...ownCollections(app), ...steamCollections(app)])];
}

export function allCollections(apps: AppLike[], locale?: string): string[] {
  return [...new Set(apps.flatMap(appCollections))].sort((left, right) =>
    left.localeCompare(right, locale, { numeric: true, sensitivity: 'base' }),
  );
}

export type Membership = 'all' | 'some' | 'none';

export function membership(apps: AppLike[], name: string): Membership {
  const count = apps.filter((app) => ownCollections(app).includes(name)).length;
  return count === 0 ? 'none' : count === apps.length ? 'all' : 'some';
}

/** New own collections per application, for only the applications that change. */
export function membershipChanges(
  apps: AppLike[],
  choices: ReadonlyMap<string, boolean>,
): Record<string, string[]> {
  const changes: Record<string, string[]> = {};
  for (const app of apps) {
    const uuid = typeof app.uuid === 'string' ? app.uuid : '';
    if (!uuid) continue;
    const before = ownCollections(app);
    const mirrored = new Set(steamCollections(app));
    const after = new Set(before);
    for (const [name, wanted] of choices) {
      // Steam already puts the game there, so there is nothing to add.
      if (wanted && !mirrored.has(name)) after.add(name);
      else if (!wanted) after.delete(name);
    }
    if (after.size !== before.length || before.some((name) => !after.has(name)))
      changes[uuid] = [...after];
  }
  return changes;
}
