import { join } from 'node:path';
import { tmpdir } from 'node:os';
import { expect, localRoute, test, type Page } from './fixtures';

const shots =
  process.env.VIBEPOLLO_TEST_OUTPUT ||
  process.env.VIBESHINE_TEST_OUTPUT ||
  join(tmpdir(), 'vibepollo-ui-results');

test.use({ settingsLevel: 'simple' });

async function host(
  page: Page,
  platform: string,
  config: Record<string, unknown> = {},
  ready = true,
) {
  const patches: Record<string, unknown>[] = [];
  await localRoute(page, '**/api/**', async (route, request) => {
    const path = new URL(request.url()).pathname;
    if (!path.startsWith('/api/')) return route.fallback();
    let body: unknown = { status: true };
    if (path === '/api/auth/status')
      body = { authenticated: true, login_required: false, credentials_configured: true };
    else if (path === '/api/configLocale') body = { locale: 'en' };
    else if (path === '/api/csrf-token') body = { csrf_token: 'test-token' };
    else if (path === '/api/config') {
      if (request.method() === 'PATCH') {
        patches.push(request.postDataJSON() as Record<string, unknown>);
        Object.assign(config, request.postDataJSON());
      } else body = { status: true, ...config };
    } else if (path === '/api/metadata')
      body = {
        platform,
        version: '1.0.0',
        windows_build_number: 26100,
        virtual_display: { capable: ready, ready },
      };
    await route.fulfill({ json: body });
  });
  return patches;
}

test('settings open on a short list with help, and save only what changed', async ({ page }) => {
  const patches = await host(page, 'windows');
  await page.goto('/v2/settings');
  await expect(page.getByRole('heading', { name: 'The settings most people need' })).toBeVisible();
  await expect(page.locator('.settings-nav')).toHaveCount(0);
  await expect(page.getByRole('switch', { name: 'Start on the Home screen' })).toBeChecked();
  await expect(page.getByRole('switch', { name: 'Copy my Steam collections' })).toHaveCount(0);

  const help = page.getByRole('button', { name: 'What is “Add my Xbox games”?' });
  await expect(page.getByText('Finds games installed by the Xbox app')).not.toBeVisible();
  await help.click();
  await expect(help).toHaveAttribute('aria-expanded', 'true');
  await expect(page.getByText('Finds games installed by the Xbox app')).toBeVisible();
  await page.screenshot({ path: join(shots, 'simple-settings.png'), fullPage: true });

  await page.locator('label[for="simple-steam_library"]').click();
  await expect(page.getByRole('switch', { name: 'Copy my Steam collections' })).toBeChecked();
  await page.getByRole('button', { name: 'Save changes', exact: true }).click();
  await expect
    .poll(() => patches)
    .toEqual([{ steam_enabled: true, steam_auto_sync: true, steam_sync_all_installed: true }]);

  await page.getByRole('button', { name: 'Use recommended settings' }).click();
  await expect(page.getByText('You are using the recommended settings.')).toBeVisible();
  await page.getByRole('button', { name: 'Save changes', exact: true }).click();
  await expect.poll(() => patches.at(-1)).toEqual({ xbox_enabled: true });
});

test('advanced settings are one switch away and the choice is remembered', async ({ page }) => {
  await host(page, 'windows');
  await page.goto('/v2/settings');
  await page.locator('.settings-level').click();
  await expect(page.locator('.settings-nav')).toBeVisible();
  await page.reload();
  await expect(page.locator('.settings-nav')).toBeVisible();
  await page.locator('.settings-level').click();
  await expect(page.locator('.settings-nav')).toHaveCount(0);
  await page.reload();
  await expect(page.getByRole('heading', { name: 'The settings most people need' })).toBeVisible();
});

test('search and direct links reach advanced settings from the short list', async ({ page }) => {
  await host(page, 'windows');
  await page.goto('/v2/settings');
  await page.getByRole('searchbox', { name: 'Search settings' }).fill('home_browser');
  await expect(page.locator('#setting-home_browser')).toBeVisible();
  await page.getByRole('searchbox', { name: 'Search settings' }).fill('');
  await expect(page.getByRole('heading', { name: 'The settings most people need' })).toBeVisible();
  await page.goto('/v2/settings?category=network#setting-port');
  await expect(page.locator('#setting-port')).toBeVisible();
});

test('a custom advanced value is shown as on and survives untouched', async ({ page }) => {
  const patches = await host(page, 'linux', {
    virtual_display_mode: 'shared',
    home_mode: 'first',
    steam_auto_sync: true,
  });
  await page.goto('/v2/settings');
  const match = page.getByRole('switch', { name: 'Fit the picture to my device' });
  await expect(match).toBeChecked();
  await expect(page.getByRole('switch', { name: 'Add my Xbox games' })).toHaveCount(0);
  await expect(page.getByRole('switch', { name: 'Add my Steam games' })).toBeChecked();
  await expect(page.getByText('You are using the recommended settings.')).toBeVisible();
  await page.locator('label[for="simple-play_away"]').click();
  await expect(page.getByText('This PC becomes reachable from the internet.')).toBeVisible();
  await page.getByRole('button', { name: 'Save changes', exact: true }).click();
  await expect.poll(() => patches).toEqual([{ upnp: true }]);
});

test('virtual screen choices explain themselves when the PC cannot use them', async ({ page }) => {
  await host(page, 'linux', {}, false);
  await page.goto('/v2/settings');
  await expect(page.getByRole('switch', { name: 'Fit the picture to my device' })).toBeDisabled();
  await expect(page.getByText('This PC does not have a working virtual screen')).toBeVisible();
});
