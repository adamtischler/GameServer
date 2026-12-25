<script setup lang="ts">
import { computed, nextTick, onBeforeUnmount, onMounted, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';

import { ApiError } from '@/api/client';
import HomeCover from '@/components/home/HomeCover.vue';
import HomeKeyboard from '@/components/home/HomeKeyboard.vue';
import {
  homeErrorMessage,
  homeGet,
  homePost,
  signInToHome,
  type HomeApp,
  type HomeLibrary,
  type HomeSession,
  type InstallableGame,
  type InstallProgress,
} from '@/services/home';
import {
  heldCommands,
  nextInDirection,
  PadRepeater,
  type Direction,
  type PadCommand,
} from '@/utils/homeNavigation';

type Tab = 'games' | 'install';

const POLL_MS = 2500;

const { t, locale } = useI18n();
const root = ref<HTMLElement | null>(null);
const dialog = ref<HTMLElement | null>(null);
const searchInput = ref<HTMLInputElement | null>(null);
const library = ref<HomeLibrary | null>(null);
const session = ref<HomeSession | null>(null);
const installable = ref<InstallableGame[]>([]);
const installs = ref<InstallProgress[]>([]);
const state = ref<'loading' | 'ready' | 'expired' | 'failed'>('loading');
const tab = ref<Tab>('games');
const collection = ref('');
const search = ref('');
const keyboardOpen = ref(false);
const installableLoading = ref(false);
const starting = ref('');
const notice = ref<{ text: string; error: boolean } | null>(null);
const pendingInstall = ref<InstallableGame | null>(null);
const confirmQuit = ref(false);
const usingPad = ref(false);
const clock = ref('');

let returnFocus: HTMLElement | null = null;
let poll: number | undefined;
let frame = 0;
let noticeTimer: number | undefined;
let installableLoadedAt = 0;
const pad = new PadRepeater();

const running = computed(() => {
  const app = session.value?.app;
  return app && !app.is_home ? app : null;
});

const collections = computed(() => {
  if (tab.value === 'games') return library.value?.collections.map((item) => item.name) ?? [];
  const names = new Set(installable.value.flatMap((game) => game.collections));
  return [...names].sort((a, b) => a.localeCompare(b, locale.value));
});

const matches = (name: string): boolean =>
  name
    .toLocaleLowerCase(locale.value)
    .includes(search.value.trim().toLocaleLowerCase(locale.value));

const games = computed(() =>
  (library.value?.apps ?? [])
    .filter(
      (app) =>
        (!collection.value || app.collections.includes(collection.value)) && matches(app.name),
    )
    .sort((a, b) => a.name.localeCompare(b.name, locale.value, { numeric: true })),
);

const catalogue = computed(() =>
  installable.value
    .filter(
      (game) =>
        (!collection.value || game.collections.includes(collection.value)) && matches(game.name),
    )
    // The Game Pass and Steam lists can be long; search narrows the rest.
    .slice(0, 300),
);

const canInstall = computed(() => (library.value?.install_providers.length ?? 0) > 0);

function storeName(provider: string): string {
  return provider === 'xbox' ? t('ui.home.store.xbox') : t('ui.home.store.steam');
}

function say(text: string, error = false): void {
  notice.value = { text, error };
  window.clearTimeout(noticeTimer);
  noticeTimer = window.setTimeout(() => (notice.value = null), error ? 9000 : 6000);
}

function fail(cause: unknown): void {
  if (cause instanceof ApiError && cause.status === 401) {
    state.value = 'expired';
    return;
  }
  say(homeErrorMessage(cause) || t('ui.home.error.generic'), true);
}

async function loadLibrary(): Promise<void> {
  try {
    library.value = await homeGet<HomeLibrary>('library');
    session.value = library.value.session;
    if (collection.value && !collections.value.includes(collection.value)) collection.value = '';
    const first = state.value !== 'ready';
    state.value = 'ready';
    if (first) {
      await nextTick();
      focusFirst();
    }
  } catch (cause) {
    if (cause instanceof ApiError && cause.status === 401) state.value = 'expired';
    else if (state.value !== 'ready') state.value = 'failed';
  }
}

async function loadInstallable(): Promise<void> {
  if (installableLoading.value || Date.now() - installableLoadedAt < 60_000) return;
  installableLoading.value = true;
  try {
    installable.value = (await homeGet<{ games: InstallableGame[] }>('installable')).games;
    installableLoadedAt = Date.now();
  } catch (cause) {
    fail(cause);
  } finally {
    installableLoading.value = false;
  }
}

let ticks = 0;
async function refresh(): Promise<void> {
  clock.value = new Date().toLocaleTimeString(locale.value, { hour: 'numeric', minute: '2-digit' });
  if (document.hidden || state.value === 'expired') return;
  if (state.value !== 'ready') {
    await loadLibrary();
    return;
  }
  try {
    session.value = await homeGet<HomeSession>('session');
    if (canInstall.value) {
      const before = installs.value.length;
      installs.value = (await homeGet<{ installs: InstallProgress[] }>('installs')).installs;
      // A finished download is a new game in the library.
      if (installs.value.length < before) installableLoadedAt = 0;
    }
    if (++ticks % 6 === 0) await loadLibrary();
  } catch (cause) {
    // A brief restart of the host recovers by itself; an expired sign-in does not.
    if (cause instanceof ApiError && cause.status === 401) state.value = 'expired';
  }
}

async function launch(app: HomeApp): Promise<void> {
  if (starting.value) return;
  if (running.value?.uuid === app.uuid) {
    await control('hide');
    return;
  }
  starting.value = app.name;
  try {
    await homePost('launch', { uuid: app.uuid });
    session.value = await homeGet<HomeSession>('session');
  } catch (cause) {
    fail(cause);
  } finally {
    starting.value = '';
  }
}

async function control(action: 'hide' | 'quit'): Promise<void> {
  try {
    await homePost('home', { action });
    session.value = await homeGet<HomeSession>('session');
  } catch (cause) {
    fail(cause);
  }
}

async function runAction(id: string): Promise<void> {
  try {
    await homePost('action', { id });
  } catch (cause) {
    fail(cause);
  }
}

async function install(): Promise<void> {
  const game = pendingInstall.value;
  if (!game) return;
  closeDialog();
  try {
    await homePost('install', { provider: game.provider, id: game.id });
    say(t('ui.home.install.opened', { store: storeName(game.provider), name: game.name }));
  } catch (cause) {
    fail(cause);
  }
}

async function quitGame(): Promise<void> {
  closeDialog();
  await control('quit');
}

async function openDialog(): Promise<void> {
  returnFocus = document.activeElement instanceof HTMLElement ? document.activeElement : null;
  await nextTick();
  dialog.value?.querySelector<HTMLElement>('[data-nav]')?.focus();
}

function closeDialog(): void {
  pendingInstall.value = null;
  confirmQuit.value = false;
  if (returnFocus?.isConnected) returnFocus.focus();
  else focusFirst();
}

function askInstall(game: InstallableGame): void {
  pendingInstall.value = game;
  void openDialog();
}

function askQuit(): void {
  confirmQuit.value = true;
  void openDialog();
}

const dialogOpen = computed(() => confirmQuit.value || pendingInstall.value !== null);

function targets(): HTMLElement[] {
  const scope = dialogOpen.value ? dialog.value : root.value;
  return [...(scope?.querySelectorAll<HTMLElement>('[data-nav]:not(:disabled)') ?? [])];
}

function focusFirst(): void {
  (
    root.value?.querySelector<HTMLElement>('[data-nav-first]') ??
    root.value?.querySelector<HTMLElement>('[data-game]') ??
    targets()[0]
  )?.focus();
}

function move(direction: Direction): void {
  const items = targets();
  const current = items.indexOf(document.activeElement as HTMLElement);
  if (current < 0) {
    if (dialogOpen.value) items[0]?.focus();
    else focusFirst();
    return;
  }
  const next = nextInDirection(
    items.map((item) => item.getBoundingClientRect()),
    current,
    direction,
  );
  if (next < 0) return;
  items[next].focus({ preventScroll: true });
  items[next].scrollIntoView({ block: 'center', inline: 'nearest' });
}

function selectTab(next: Tab): void {
  if (next === 'install' && !canInstall.value) return;
  tab.value = next;
}

function stepCollection(step: number): void {
  const all = ['', ...collections.value];
  const index = Math.max(0, all.indexOf(collection.value));
  collection.value = all[(index + step + all.length) % all.length];
}

function back(): void {
  if (dialogOpen.value) closeDialog();
  else if (keyboardOpen.value) keyboardOpen.value = false;
  else if (search.value) search.value = '';
  else if (tab.value === 'install') selectTab('games');
  else if (collection.value) collection.value = '';
  else if (running.value) void control('hide');
}

async function openKeyboard(): Promise<void> {
  keyboardOpen.value = true;
  await nextTick();
  root.value?.querySelector<HTMLElement>('.home-keyboard [data-nav]')?.focus();
}

function run(command: PadCommand): void {
  if (command === 'select') {
    const active = document.activeElement;
    if (active === searchInput.value) void openKeyboard();
    else if (active instanceof HTMLElement && targets().includes(active)) active.click();
    else move('down');
  } else if (command === 'back') back();
  else if (['up', 'down', 'left', 'right'].includes(command)) move(command as Direction);
  else if (dialogOpen.value) return;
  else if (command === 'search') void openKeyboard();
  else if (command === 'tab') selectTab(tab.value === 'games' ? 'install' : 'games');
  else stepCollection(command === 'next' ? 1 : -1);
}

function readPads(now: number): void {
  frame = window.requestAnimationFrame(readPads);
  const held = heldCommands(navigator.getGamepads?.() ?? []);
  // The same controller drives the game, so ignore it unless Home is in front.
  if (!document.hasFocus() || starting.value) {
    pad.suspend(held);
    return;
  }
  const commands = pad.update(held, now);
  if (commands.length) usingPad.value = true;
  commands.forEach(run);
}

function onKeydown(event: KeyboardEvent): void {
  if (event.ctrlKey || event.altKey || event.metaKey) return;
  const typing = event.target === searchInput.value;
  const arrows: Record<string, Direction> = {
    ArrowUp: 'up',
    ArrowDown: 'down',
    ArrowLeft: 'left',
    ArrowRight: 'right',
  };
  const direction = arrows[event.key];
  if (direction && !(typing && ['left', 'right'].includes(direction))) {
    event.preventDefault();
    usingPad.value = false;
    move(direction);
  } else if (event.key === 'Escape') {
    event.preventDefault();
    back();
  } else if (event.key === 'PageDown' || event.key === 'PageUp') {
    event.preventDefault();
    stepCollection(event.key === 'PageDown' ? 1 : -1);
  } else if (event.key === '/' && !typing) {
    event.preventDefault();
    searchInput.value?.focus();
  }
}

watch(tab, async (next) => {
  collection.value = '';
  search.value = '';
  keyboardOpen.value = false;
  if (next === 'install') await loadInstallable();
  await nextTick();
  root.value?.querySelector<HTMLElement>('[data-game]')?.focus();
});

watch(collection, async () => {
  await nextTick();
  // Keep focus on the chip a mouse or keyboard user just pressed.
  if (!document.activeElement || document.activeElement === document.body) focusFirst();
  root.value
    ?.querySelector<HTMLElement>('.home-collections [aria-pressed="true"]')
    ?.scrollIntoView({ block: 'nearest', inline: 'center' });
});

onMounted(async () => {
  window.addEventListener('keydown', onKeydown);
  frame = window.requestAnimationFrame(readPads);
  try {
    await signInToHome();
  } catch {
    state.value = 'expired';
    return;
  }
  await loadLibrary();
  await refresh();
  poll = window.setInterval(() => void refresh(), POLL_MS);
});

onBeforeUnmount(() => {
  window.removeEventListener('keydown', onKeydown);
  window.cancelAnimationFrame(frame);
  window.clearInterval(poll);
  window.clearTimeout(noticeTimer);
});
</script>

<template>
  <main ref="root" class="home" data-theme="dark">
    <div v-if="state !== 'ready'" class="home-message" role="status">
      <h1>
        {{
          t(
            state === 'loading'
              ? 'ui.home.loading'
              : state === 'expired'
                ? 'ui.home.expired.title'
                : 'ui.home.failed.title',
          )
        }}
      </h1>
      <p v-if="state !== 'loading'">
        {{ t(state === 'expired' ? 'ui.home.expired.body' : 'ui.home.failed.body') }}
      </p>
    </div>

    <template v-else-if="library">
      <header class="home-top">
        <nav class="home-tabs" :aria-label="t('ui.home.tabs')">
          <button
            type="button"
            data-nav
            :aria-current="tab === 'games' ? 'page' : undefined"
            @click="selectTab('games')"
          >
            {{ t('ui.home.games') }}
          </button>
          <button
            v-if="canInstall"
            type="button"
            data-nav
            :aria-current="tab === 'install' ? 'page' : undefined"
            @click="selectTab('install')"
          >
            {{ t('ui.home.install.tab') }}
          </button>
        </nav>
        <input
          ref="searchInput"
          v-model="search"
          data-nav
          type="search"
          class="home-search"
          autocomplete="off"
          :placeholder="t('ui.home.search')"
          :aria-label="t('ui.home.search')"
        />
        <div class="home-actions">
          <button
            v-for="item in library.actions"
            :key="item.id"
            type="button"
            data-nav
            @click="runAction(item.id)"
          >
            {{ item.label }}
          </button>
        </div>
        <time class="home-clock">{{ clock }}</time>
      </header>

      <section v-if="running" class="home-running" :aria-label="t('ui.home.running.label')">
        <div>
          <span>{{ t('ui.home.running.label') }}</span>
          <strong>{{ running.name }}</strong>
        </div>
        <button type="button" class="home-primary" data-nav data-nav-first @click="control('hide')">
          {{ t('ui.home.running.back') }}
        </button>
        <button type="button" data-nav @click="askQuit">{{ t('ui.home.running.quit') }}</button>
      </section>

      <section v-if="installs.length" class="home-installs" :aria-label="t('ui.home.install.now')">
        <div v-for="item in installs" :key="`${item.provider}-${item.id}`">
          <span>{{ item.name }}</span>
          <progress max="100" :value="item.percent ?? undefined" :aria-label="item.name" />
          <span>{{
            item.state === 'paused'
              ? t('ui.home.install.paused')
              : item.percent === null
                ? t('ui.home.install.waiting')
                : `${Math.floor(item.percent)}%`
          }}</span>
        </div>
      </section>

      <HomeKeyboard v-if="keyboardOpen" v-model="search" @close="back" />

      <div
        v-if="collections.length"
        class="home-collections"
        role="group"
        :aria-label="t('ui.home.collections')"
      >
        <button type="button" data-nav :aria-pressed="collection === ''" @click="collection = ''">
          {{ t('ui.home.all') }}
        </button>
        <button
          v-for="name in collections"
          :key="name"
          type="button"
          data-nav
          :aria-pressed="collection === name"
          @click="collection = name"
        >
          {{ name }}
        </button>
      </div>

      <div v-if="tab === 'games'" class="home-grid">
        <button
          v-for="app in games"
          :key="app.uuid"
          type="button"
          class="home-game"
          data-nav
          data-game
          @click="launch(app)"
        >
          <HomeCover :key="`${app.uuid}-${app.cover_version}`" :uuid="app.uuid" :name="app.name" />
          <span class="home-game__name">{{ app.name }}</span>
          <span v-if="running?.uuid === app.uuid" class="home-game__note">{{
            t('ui.home.running.label')
          }}</span>
        </button>
      </div>
      <div v-else class="home-grid" :aria-busy="installableLoading">
        <button
          v-for="game in catalogue"
          :key="`${game.provider}-${game.id}`"
          type="button"
          class="home-game"
          data-nav
          data-game
          @click="askInstall(game)"
        >
          <HomeCover :url="game.image_url" :name="game.name" />
          <span class="home-game__name">{{ game.name }}</span>
          <span class="home-game__note">{{ storeName(game.provider) }}</span>
        </button>
      </div>

      <p v-if="tab === 'games' && !games.length" class="home-empty">
        {{ t(library.apps.length ? 'ui.home.no_match' : 'ui.home.empty') }}
      </p>
      <p v-else-if="tab === 'install' && !catalogue.length" class="home-empty">
        {{
          t(
            installableLoading
              ? 'ui.home.install.loading'
              : installable.length
                ? 'ui.home.no_match'
                : 'ui.home.install.empty',
          )
        }}
      </p>

      <footer v-if="usingPad" class="home-hints" aria-hidden="true">
        <span><kbd>A</kbd>{{ t('ui.home.hint.select') }}</span>
        <span><kbd>B</kbd>{{ t('ui.home.hint.back') }}</span>
        <span><kbd>X</kbd>{{ t('ui.home.hint.search') }}</span>
        <span v-if="canInstall"><kbd>Y</kbd>{{ t('ui.home.hint.tab') }}</span>
        <span v-if="collections.length"
          ><kbd>LB</kbd><kbd>RB</kbd>{{ t('ui.home.collections') }}</span
        >
      </footer>
    </template>

    <div v-if="starting" class="home-overlay" role="status">
      <p>{{ t('ui.home.starting', { name: starting }) }}</p>
    </div>

    <div v-if="dialogOpen" class="home-overlay" @click.self="closeDialog">
      <div
        ref="dialog"
        class="home-dialog"
        role="dialog"
        aria-modal="true"
        aria-labelledby="home-dialog-title"
      >
        <template v-if="pendingInstall">
          <h2 id="home-dialog-title">
            {{ t('ui.home.install.title', { name: pendingInstall.name }) }}
          </h2>
          <p>
            {{ t('ui.home.install.body', { store: storeName(pendingInstall.provider) }) }}
          </p>
          <button type="button" class="home-primary" data-nav @click="install">
            {{ t('ui.home.install.confirm', { store: storeName(pendingInstall.provider) }) }}
          </button>
        </template>
        <template v-else>
          <h2 id="home-dialog-title">
            {{ t('ui.home.quit.title', { name: running?.name ?? '' }) }}
          </h2>
          <p>{{ t('ui.home.quit.body') }}</p>
          <button type="button" class="home-primary" data-nav @click="quitGame">
            {{ t('ui.home.running.quit') }}
          </button>
        </template>
        <button type="button" data-nav @click="closeDialog">{{ t('_common.cancel') }}</button>
      </div>
    </div>

    <p
      v-if="notice"
      class="home-notice"
      :class="{ 'home-notice--error': notice.error }"
      role="alert"
    >
      {{ notice.text }}
    </p>
  </main>
</template>

<style scoped>
.home {
  min-height: 100vh;
  padding: clamp(20px, 3vw, 56px) clamp(20px, 4vw, 80px) 88px;
  color: var(--vs-color-text-primary);
  background: var(--vs-color-bg-canvas);
  /* Text grows with the screen so it stays readable from a sofa. */
  font-size: clamp(16px, 1.05vw, 30px);
  line-height: 1.4;
}

.home button,
.home-search {
  border: 0;
  border-radius: 10px;
  color: inherit;
  background: var(--vs-color-bg-subtle);
  font: inherit;
}

.home button {
  min-height: 2.75em;
  padding: 0 1.1em;
  cursor: pointer;
}

.home button:hover {
  background: var(--vs-color-bg-raised);
}

.home :deep(:focus-visible),
.home :deep([data-nav]:focus) {
  outline: 3px solid var(--vs-color-focus);
  outline-offset: 3px;
}

.home button.home-primary {
  color: var(--vs-button-primary-fg);
  background: var(--vs-button-primary-bg);
  font-weight: 600;
}

.home-top {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: 1em;
  margin-bottom: 1.75em;
}

.home-tabs,
.home-actions,
.home-collections {
  display: flex;
  gap: 0.5em;
}

.home-tabs {
  /* Lines the first word up with the covers below it. */
  margin-inline-start: -0.8em;
}

.home .home-tabs button {
  padding: 0 0.6em;
  color: var(--vs-color-text-secondary);
  background: transparent;
  font-size: 1.4em;
  font-weight: 600;
}

.home .home-tabs button[aria-current='page'] {
  color: var(--vs-color-text-primary);
}

.home-search {
  width: min(16em, 100%);
  height: 2.75em;
  padding: 0 1em;
  margin-inline-start: auto;
}

.home-clock {
  min-width: 4em;
  color: var(--vs-color-text-secondary);
  font-variant-numeric: tabular-nums;
  text-align: end;
}

.home-running {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: 0.75em;
  padding: 1.1em 1.4em;
  margin-bottom: 1.75em;
  border-radius: 14px;
  background: var(--vs-color-bg-surface);
}

.home-running > div {
  flex: 1 1 14em;
}

.home-running span,
.home-running strong {
  display: block;
}

.home-running span {
  color: var(--vs-color-text-secondary);
  font-size: 0.85em;
}

.home-running strong {
  font-size: 1.35em;
}

.home-installs {
  display: grid;
  gap: 0.6em;
  margin-bottom: 1.75em;
}

.home-installs > div {
  display: grid;
  grid-template-columns: minmax(0, 14em) minmax(0, 1fr) 5em;
  align-items: center;
  gap: 1em;
}

.home-installs progress {
  width: 100%;
  accent-color: var(--vs-color-accent-default);
}

.home-installs span:last-child {
  color: var(--vs-color-text-secondary);
  text-align: end;
}

.home-keyboard {
  margin-bottom: 1.75em;
}

.home-collections {
  padding: 6px;
  margin: 0 -6px 1.25em;
  overflow-x: auto;
  scrollbar-width: none;
}

.home .home-collections button {
  flex: none;
  min-height: 2.4em;
  border-radius: 999px;
}

.home .home-collections button[aria-pressed='true'] {
  color: var(--vs-button-primary-fg);
  background: var(--vs-button-primary-bg);
}

.home-grid {
  display: grid;
  grid-template-columns: repeat(auto-fill, minmax(clamp(130px, 11vw, 300px), 1fr));
  gap: 1.75em 1.4em;
}

.home .home-game {
  display: grid;
  align-content: start;
  gap: 0.35em;
  padding: 0;
  border-radius: 12px;
  background: transparent;
  text-align: start;
  transition: transform var(--vs-motion-duration-control) var(--vs-motion-easing-standard);
}

.home .home-game:focus,
.home .home-game:hover {
  transform: scale(1.04);
}

.home .home-game:focus {
  outline: none;
}

.home .home-game:focus :deep(.home-cover) {
  outline: 3px solid var(--vs-color-focus);
  outline-offset: 3px;
}

.home-game__name {
  display: -webkit-box;
  overflow: hidden;
  margin-top: 0.35em;
  font-weight: 500;
  line-height: 1.3;
  -webkit-box-orient: vertical;
  -webkit-line-clamp: 2;
}

.home-game__note {
  color: var(--vs-color-text-secondary);
  font-size: 0.85em;
}

.home-empty,
.home-message p {
  max-width: 34em;
  color: var(--vs-color-text-secondary);
}

.home-message {
  display: grid;
  min-height: 70vh;
  place-content: center;
  text-align: center;
}

.home-message h1 {
  margin: 0 0 0.4em;
  font-size: 1.6em;
}

.home-hints {
  position: fixed;
  right: 0;
  bottom: 0;
  left: 0;
  display: flex;
  justify-content: flex-end;
  gap: 1.75em;
  padding: 0.9em clamp(20px, 4vw, 80px);
  color: var(--vs-color-text-secondary);
  background: var(--vs-color-bg-canvas);
}

.home-hints kbd {
  padding: 0.1em 0.5em;
  margin-inline-end: 0.4em;
  border-radius: 6px;
  color: var(--vs-color-text-primary);
  background: var(--vs-color-bg-raised);
  font: inherit;
  font-size: 0.85em;
}

.home-overlay {
  position: fixed;
  z-index: 20;
  inset: 0;
  display: grid;
  place-items: center;
  padding: 24px;
  background: var(--vs-overlay-backdrop);
}

.home-overlay > p {
  font-size: 1.6em;
}

.home-dialog {
  display: flex;
  width: min(30em, 100%);
  flex-wrap: wrap;
  gap: 0.75em;
  padding: 1.75em;
  border-radius: 16px;
  background: var(--vs-color-bg-surface);
}

.home-dialog h2,
.home-dialog p {
  flex: 1 0 100%;
  margin: 0;
}

.home-dialog h2 {
  font-size: 1.35em;
}

.home-dialog p {
  margin-bottom: 0.5em;
  color: var(--vs-color-text-secondary);
}

.home-notice {
  position: fixed;
  z-index: 30;
  bottom: 4.5em;
  left: 50%;
  max-width: min(40em, 90vw);
  padding: 0.9em 1.4em;
  margin: 0;
  border-radius: 12px;
  background: var(--vs-color-bg-raised);
  box-shadow: var(--vs-shadow-overlay);
  transform: translateX(-50%);
}

.home-notice--error {
  border-inline-start: 4px solid var(--vs-color-status-danger);
}

@media (max-width: 700px) {
  .home-search {
    width: 100%;
    order: 1;
    margin: 0;
  }
}

@media (prefers-reduced-motion: reduce) {
  .home .home-game {
    transition: none;
  }
}
</style>
