import { join } from 'node:path';
import { tmpdir } from 'node:os';
import { expect, localRoute, test, type Page } from './fixtures';

const shots =
  process.env.VIBEPOLLO_TEST_OUTPUT ||
  process.env.VIBESHINE_TEST_OUTPUT ||
  join(tmpdir(), 'vibepollo-ui-results');

const names = [
  'Astro Drift',
  'Beacon',
  'Castle Quarry',
  'Deep Current',
  'Ember Road',
  'Forza Peak',
  'Glass Garden',
];
const apps = names.map((name, index) => ({
  uuid: `00000000-0000-4000-8000-00000000000${index}`,
  name,
  source: index % 2 ? 'xbox' : 'steam',
  collections: index < 2 ? ['Co-op'] : index < 4 ? ['Racing'] : [],
  cover_version: 1,
  needs_reconnect: false,
}));

async function homeHost(page: Page) {
  const state = {
    calls: [] as { path: string; body: unknown }[],
    app: { uuid: 'home', name: 'Home', is_home: true } as {
      uuid: string;
      name: string;
      is_home: boolean;
    },
    installs: [] as unknown[],
    launch: { status: 200, body: { status: true } as Record<string, unknown> },
    codes: ['good'],
  };
  const session = () => ({ active: true, yours: true, home: true, app: state.app });
  await localRoute(page, '**/api/**', async (route, request) => {
    const url = new URL(request.url());
    if (!url.pathname.startsWith('/api/')) return route.fallback();
    if (url.pathname === '/api/configLocale') return route.fulfill({ json: { locale: 'en' } });
    const path = url.pathname.replace('/api/home/v1/', '');
    if (path === 'token') {
      const { code } = request.postDataJSON() as { code: string };
      const index = state.codes.indexOf(code);
      if (index < 0) return route.fulfill({ status: 401, json: { status: false } });
      state.codes.splice(index, 1);
      return route.fulfill({ json: { status: true, token: 'home-token' } });
    }
    if (request.headers()['x-gameserver-home'] !== 'home-token')
      return route.fulfill({ status: 401, json: { status: false, code: 'signed_out' } });
    if (request.method() === 'POST') {
      const body = request.postDataJSON() as Record<string, string>;
      state.calls.push({ path, body });
      if (path === 'launch' && state.launch.status === 200)
        state.app = { ...apps.find((app) => app.uuid === body.uuid)!, is_home: false };
      if (path === 'home' && body.action === 'quit')
        state.app = { uuid: 'home', name: 'Home', is_home: true };
      if (path === 'launch')
        return route.fulfill({ status: state.launch.status, json: state.launch.body });
      return route.fulfill({ status: path === 'install' ? 202 : 200, json: { status: true } });
    }
    if (path === 'library')
      return route.fulfill({
        json: {
          version: 1,
          session: session(),
          apps,
          collections: [
            { name: 'Co-op', apps: [apps[0].uuid, apps[1].uuid] },
            { name: 'Racing', apps: [apps[2].uuid, apps[3].uuid] },
          ],
          actions: [{ id: 'game_bar', label: 'Xbox Game Bar' }],
          install_providers: ['steam', 'xbox'],
        },
      });
    if (path === 'session') return route.fulfill({ json: session() });
    if (path === 'installs') return route.fulfill({ json: { installs: state.installs } });
    if (path === 'installable')
      return route.fulfill({
        json: {
          games: [
            { provider: 'steam', id: '570', name: 'Dota 2', collections: ['Backlog'] },
            { provider: 'xbox', id: '9NBLGGH4', name: 'Sea of Thieves', collections: [] },
          ],
        },
      });
    return route.fulfill({ status: 404, body: '' });
  });
  return state;
}

test('Home signs in once, hides its code and starts a game without the web login', async ({
  page,
}) => {
  const host = await homeHost(page);
  await page.goto('/v2/home#code=good');
  const first = page.getByRole('button', { name: 'Astro Drift' });
  await expect(first).toBeFocused();
  expect(page.url()).not.toContain('code');
  await page.screenshot({ path: join(shots, 'home.png') });

  await page.keyboard.press('ArrowRight');
  await expect(page.getByRole('button', { name: 'Beacon' })).toBeFocused();
  await page.keyboard.press('Enter');
  await expect.poll(() => host.calls).toEqual([{ path: 'launch', body: { uuid: apps[1].uuid } }]);
  await expect(page.getByRole('region', { name: 'Now playing' })).toContainText('Beacon');
  await page.screenshot({ path: join(shots, 'home-running.png') });

  // The token outlives a reload; the spent code does not matter.
  await page.reload();
  await expect(page.getByRole('button', { name: 'Back to game' })).toBeFocused();

  await page.getByRole('button', { name: 'Quit game' }).click();
  await expect(page.getByRole('dialog')).toContainText('Quit Beacon?');
  await page.keyboard.press('Escape');
  await expect(page.getByRole('dialog')).toHaveCount(0);
  await page.getByRole('button', { name: 'Quit game' }).click();
  await page.getByRole('dialog').getByRole('button', { name: 'Quit game' }).click();
  await expect(page.getByRole('region', { name: 'Now playing' })).toHaveCount(0);
  expect(host.calls.at(-1)).toEqual({ path: 'home', body: { action: 'quit' } });
});

test('Home filters by collection and search, and opens PC tools', async ({ page }) => {
  const host = await homeHost(page);
  await page.goto('/v2/home#code=good');
  await page.getByRole('button', { name: 'Racing', exact: true }).click();
  await expect(page.locator('[data-game]')).toHaveCount(2);
  await page.keyboard.press('PageDown');
  await expect(page.locator('[data-game]')).toHaveCount(apps.length);
  await page.getByRole('searchbox', { name: 'Search games' }).fill('gla');
  await expect(page.locator('[data-game]')).toHaveCount(1);
  await page.getByRole('searchbox', { name: 'Search games' }).fill('zzz');
  await expect(page.getByText('No games match.')).toBeVisible();
  await page.getByRole('button', { name: 'Xbox Game Bar' }).click();
  await expect.poll(() => host.calls.at(-1)).toEqual({ path: 'action', body: { id: 'game_bar' } });
});

test('Home installs a game and follows the download', async ({ page }) => {
  const host = await homeHost(page);
  await page.goto('/v2/home#code=good');
  await page.getByRole('button', { name: 'Install', exact: true }).click();
  await page.getByRole('button', { name: /Dota 2/ }).click();
  await expect(page.getByRole('dialog')).toContainText('Install Dota 2?');
  await page.screenshot({ path: join(shots, 'home-install.png') });
  host.installs = [
    { provider: 'steam', id: '570', name: 'Dota 2', state: 'downloading', percent: 42.7 },
  ];
  await page.getByRole('button', { name: 'Open Steam' }).click();
  await expect
    .poll(() => host.calls)
    .toEqual([{ path: 'install', body: { provider: 'steam', id: '570' } }]);
  await expect(page.getByRole('alert')).toContainText('Steam is asking where to install Dota 2');
  await expect(page.getByRole('region', { name: 'Installing now' })).toContainText('42%');
});

test('Home explains a failed start and an expired sign-in', async ({ page }) => {
  const host = await homeHost(page);
  host.launch = { status: 503, body: { status: false, code: 'busy', error: 'The PC is busy.' } };
  await page.goto('/v2/home#code=good');
  await page.getByRole('button', { name: 'Astro Drift' }).click();
  await expect(page.getByRole('alert')).toHaveText('The PC is busy.');

  await page.goto('/v2/');
  await page.evaluate(() => sessionStorage.clear());
  await page.goto('/v2/home#code=used');
  await expect(page.getByRole('heading', { name: 'This Home window has expired' })).toBeVisible();
});

test('Home works with a controller', async ({ page }) => {
  await page.addInitScript(() => {
    const pad = {
      buttons: Array.from({ length: 17 }, () => ({ pressed: false, touched: false, value: 0 })),
      axes: [0, 0, 0, 0],
    };
    Object.assign(window, { testPad: pad });
    navigator.getGamepads = () => [pad as unknown as Gamepad];
  });
  const press = async (button: number) => {
    for (const pressed of [true, false]) {
      await page.evaluate(
        ([index, value]) => {
          (window as unknown as { testPad: { buttons: { pressed: boolean }[] } }).testPad.buttons[
            index as number
          ].pressed = value as boolean;
        },
        [button, pressed],
      );
      await page.evaluate(
        () => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))),
      );
    }
  };
  const host = await homeHost(page);
  await page.goto('/v2/home#code=good');
  await expect(page.getByRole('button', { name: 'Astro Drift' })).toBeFocused();
  await press(15);
  await expect(page.getByRole('button', { name: 'Beacon' })).toBeFocused();
  await press(5);
  await expect(page.locator('[data-game]')).toHaveCount(2);
  await press(1);
  await expect(page.locator('[data-game]')).toHaveCount(apps.length);
  await press(2);
  await expect(page.getByRole('button', { name: 'A', exact: true })).toBeFocused();
  await press(15);
  await press(0);
  await expect(page.getByRole('searchbox', { name: 'Search games' })).toHaveValue('b');
  await page.screenshot({ path: join(shots, 'home-pad.png') });
  await press(1);
  await expect(page.getByRole('group', { name: 'On-screen keyboard' })).toHaveCount(0);
  expect(host.calls).toEqual([]);
});
