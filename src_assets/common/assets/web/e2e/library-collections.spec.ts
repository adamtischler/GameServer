import { join } from 'node:path';
import { tmpdir } from 'node:os';
import { expect, localRoute, test, type Page } from './fixtures';

const shots =
  process.env.VIBEPOLLO_TEST_OUTPUT ||
  process.env.VIBESHINE_TEST_OUTPUT ||
  join(tmpdir(), 'vibepollo-ui-results');

type Sent = { path: string; method: string; body: unknown };

async function host(page: Page, answers: Record<string, unknown>) {
  const sent: Sent[] = [];
  await localRoute(page, '**/api/**', async (route, request) => {
    const path = new URL(request.url()).pathname;
    if (!path.startsWith('/api/')) return route.fallback();
    if (request.method() !== 'GET')
      sent.push({ path, method: request.method(), body: request.postDataJSON() });
    const common: Record<string, unknown> = {
      '/api/auth/status': {
        authenticated: true,
        login_required: false,
        credentials_configured: true,
      },
      '/api/configLocale': { locale: 'en' },
      '/api/csrf-token': { csrf_token: 'test-token' },
      '/api/metadata': {
        platform: 'windows',
        version: '1.0.0',
        windows_build_number: 26100,
        providers: { steam: true, playnite: true },
      },
    };
    await route.fulfill({ json: answers[path] ?? common[path] ?? { status: true } });
  });
  return sent;
}

const apps = [
  { uuid: 'a', name: 'Hades', 'steam-id': '1145360', 'steam-collections': ['Roguelikes'] },
  {
    uuid: 'b',
    name: 'Halo Infinite',
    'xbox-id': 'Microsoft.Halo_8wekyb3d8bbwe',
    'xbox-managed': 'auto',
  },
  { uuid: 'c', name: 'Celeste', collections: ['Couch'] },
];

test('Xbox games join a collection, and the library filters by it', async ({ page }) => {
  const sent = await host(page, { '/api/apps': { apps } });
  await page.goto('/v2/library');
  await expect(page.getByRole('option', { name: 'Halo Infinite' })).toBeVisible();

  await page.getByRole('button', { name: 'More actions for Halo Infinite' }).press('Enter');
  await page.getByRole('menuitem', { name: 'Collections' }).click();
  const dialog = page.getByRole('dialog', { name: 'Collections for Halo Infinite' });
  await dialog.getByRole('checkbox', { name: 'Couch' }).check();
  await dialog.getByLabel('New collection').fill('Shooters');
  await page.screenshot({ path: join(shots, 'library-collections.png') });
  await dialog.getByRole('button', { name: 'Save' }).click();
  await expect(dialog).toBeHidden();
  expect(sent).toEqual([
    {
      path: '/api/apps/collections',
      method: 'POST',
      body: { apps: { b: ['Couch', 'Shooters'] } },
    },
  ]);

  await page.getByLabel('Collections', { exact: true }).selectOption('Roguelikes');
  await expect(page.getByRole('option', { name: 'Hades' })).toBeVisible();
  await expect(page.getByRole('option', { name: 'Celeste' })).toHaveCount(0);
  await expect(page).toHaveURL(/collection=Roguelikes/);
});

test('a collection that comes from Steam cannot be changed here', async ({ page }) => {
  await host(page, { '/api/apps': { apps } });
  await page.goto('/v2/library');
  await page.getByRole('button', { name: 'More actions for Hades' }).press('Enter');
  await page.getByRole('menuitem', { name: 'Collections' }).click();
  const steam = page.getByRole('dialog').getByRole('checkbox', { name: /Roguelikes/ });
  await expect(steam).toBeChecked();
  await expect(steam).toBeDisabled();
});

test('a game that is not installed can be sent to its store', async ({ page }) => {
  const sent = await host(page, {
    '/api/apps': { apps },
    '/api/home/v1/installable': {
      games: [
        { provider: 'steam', id: '620', name: 'Portal 2', collections: [] },
        { provider: 'xbox', id: '9NBLGGH4R315', name: 'Forza', collections: [] },
      ],
    },
    '/api/home/v1/installs': {
      installs: [
        { provider: 'steam', id: '70', name: 'Half-Life', state: 'downloading', percent: 41.7 },
      ],
    },
  });
  await page.goto('/v2/library');
  await page.getByRole('button', { name: 'Install games' }).click();
  const dialog = page.getByRole('dialog', { name: 'Install games' });
  await expect(dialog.getByText('41%')).toBeVisible();
  await dialog.getByLabel('Store').selectOption('xbox');
  await expect(dialog.getByText('Portal 2')).toHaveCount(0);
  await dialog.getByRole('button', { name: 'Install Forza' }).click();
  await expect(dialog.getByText(/opened on the PC/)).toBeVisible();
  await page.screenshot({ path: join(shots, 'library-install.png') });
  expect(sent).toEqual([
    {
      path: '/api/home/v1/install',
      method: 'POST',
      body: { provider: 'xbox', id: '9NBLGGH4R315' },
    },
  ]);
  await dialog.getByRole('button', { name: 'Done' }).click();
  await expect(dialog).toBeHidden();
});

test('Xbox and Steam collections are set up under Integrations', async ({ page }) => {
  const sent = await host(page, {
    '/api/xbox/status': {
      enabled: true,
      auto_sync: true,
      autosync_remove_uninstalled: true,
      catalog: true,
      games: [
        { id: 'halo', name: 'Halo Infinite' },
        { id: 'app', name: 'Accessory App', excluded: true },
      ],
    },
    '/api/steam/status': {
      enabled: true,
      available: true,
      auto_sync: true,
      sync_collections: true,
    },
    '/api/steam/games': { games: [] },
  });
  await page.goto('/v2/integrations#integration-xbox');
  await expect(page.getByRole('heading', { name: 'Xbox', exact: true })).toBeVisible();
  await page.locator('label:has(#xbox_catalog)').click();
  await expect.poll(() => sent.length).toBe(1);
  await page.getByText('Games to include').click();
  await page.getByRole('checkbox', { name: 'Halo Infinite' }).uncheck();
  await expect.poll(() => sent.length).toBe(2);
  await page.screenshot({ path: join(shots, 'integrations-xbox.png'), fullPage: true });
  await page.locator('label:has(#steam-sync-collections)').click();
  await expect
    .poll(() => sent.map(({ body }) => body))
    .toEqual([
      { xbox_catalog: false },
      {
        xbox_exclude_games: [
          { id: 'app', name: 'Accessory App' },
          { id: 'halo', name: 'Halo Infinite' },
        ],
      },
      { steam_sync_collections: false },
    ]);
});

test.describe('devices', () => {
  test.use({ settingsLevel: 'simple' });

  test('a device gets a ready-made setup, and another can copy it', async ({ page }) => {
    const device = (uuid: string, name: string) => ({
      uuid,
      name,
      perm: 0x071f1f00,
      enabled: true,
      connected: false,
      config_overrides: { max_bitrate: 50000 },
    });
    const sent = await host(page, {
      '/api/clients/list': {
        status: true,
        platform: 'windows',
        named_certs: [device('tv', 'Living room'), device('deck', 'Deck')],
      },
    });
    await page.goto('/v2/devices');
    await page
      .getByRole('article', { name: 'Living room' })
      .getByRole('button', { name: 'Edit device' })
      .click();
    await expect(page.getByRole('radio', { name: /Same as other devices/ })).toBeChecked();
    await expect(page.getByText('Client permissions')).toHaveCount(0);
    await page.getByRole('radio', { name: /^TV/ }).check();
    await page.screenshot({ path: join(shots, 'device-quick.png'), fullPage: true });
    await page.getByRole('button', { name: 'Save device' }).click();
    await expect.poll(() => sent.length).toBe(1);
    expect(sent[0].body).toMatchObject({
      uuid: 'tv',
      name: 'Living room',
      perm: 0x071f1f00,
      virtual_display_mode: 'per_client',
      virtual_display_layout: 'exclusive',
      config_overrides: { max_bitrate: 50000, dd_virtual_display_scale: -1, dd_hdr_option: 'auto' },
    });

    await page.getByRole('button', { name: 'Show all options' }).click();
    await expect(page.getByText('Client permissions')).toBeVisible();
  });
});
