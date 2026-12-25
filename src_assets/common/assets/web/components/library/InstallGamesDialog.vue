<script setup lang="ts">
import { computed, onBeforeUnmount, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';

import { apiGet, apiPost } from '@/api/client';
import { AppButton, ConfirmDialog, InlineAlert, LoadingSkeleton } from '@/components/ui';
import { homeErrorMessage, type InstallableGame, type InstallProgress } from '@/services/home';

const props = defineProps<{ open: boolean }>();
const emit = defineEmits<{ 'update:open': [value: boolean]; installed: [] }>();

const RESULT_LIMIT = 100;

const { t } = useI18n();
const games = ref<InstallableGame[]>([]);
const installs = ref<InstallProgress[]>([]);
const loading = ref(false);
const error = ref('');
const search = ref('');
const provider = ref('');
const opening = ref('');
const opened = ref<InstallableGame | null>(null);
let poll: number | undefined;

const providers = computed(() => [...new Set(games.value.map((game) => game.provider))]);
const matching = computed(() => {
  const query = search.value.trim().toLocaleLowerCase();
  return games.value.filter(
    (game) =>
      (!provider.value || game.provider === provider.value) &&
      game.name.toLocaleLowerCase().includes(query),
  );
});

function store(id: string): string {
  return id === 'xbox' ? t('ui.home.store.xbox') : t('ui.home.store.steam');
}

function progressText(item: InstallProgress): string {
  if (item.state === 'paused') return t('ui.home.install.paused');
  return item.percent === null ? t('ui.home.install.waiting') : `${Math.floor(item.percent)}%`;
}

async function loadProgress(): Promise<void> {
  try {
    const before = installs.value.length;
    installs.value =
      (await apiGet<{ installs?: InstallProgress[] }>('/api/home/v1/installs')).installs ?? [];
    if (installs.value.length < before) emit('installed');
  } catch {
    // Progress is a bonus; the list below still works without it.
  }
}

async function load(): Promise<void> {
  loading.value = true;
  error.value = '';
  try {
    games.value =
      (await apiGet<{ games?: InstallableGame[] }>('/api/home/v1/installable')).games ?? [];
  } catch (cause) {
    error.value = homeErrorMessage(cause) || t('ui.library.install.loadFailed');
  } finally {
    loading.value = false;
  }
}

async function install(game: InstallableGame): Promise<void> {
  if (opening.value) return;
  opening.value = `${game.provider}:${game.id}`;
  opened.value = null;
  error.value = '';
  try {
    await apiPost('/api/home/v1/install', { provider: game.provider, id: game.id });
    opened.value = game;
  } catch (cause) {
    error.value = homeErrorMessage(cause) || t('ui.library.install.failed');
  } finally {
    opening.value = '';
  }
}

watch(
  () => props.open,
  (open) => {
    window.clearInterval(poll);
    if (!open) return;
    opened.value = null;
    search.value = '';
    void load();
    void loadProgress();
    poll = window.setInterval(() => void loadProgress(), 3000);
  },
);
onBeforeUnmount(() => window.clearInterval(poll));
</script>

<template>
  <ConfirmDialog
    :open="open"
    :title="t('ui.library.install.title')"
    :description="t('ui.library.install.description')"
    :confirm-label="t('ui.library.install.done')"
    initial-focus="dialog"
    hide-cancel
    @update:open="emit('update:open', $event)"
  >
    <div class="install-dialog__body">
      <InlineAlert
        v-if="opened"
        tone="info"
        announce="polite"
        :title="t('ui.library.install.openedTitle', { store: store(opened.provider) })"
      >
        {{ t('ui.library.install.openedBody', { name: opened.name }) }}
      </InlineAlert>
      <InlineAlert v-if="error" tone="danger" announce="assertive" :title="error" />

      <ul v-if="installs.length" class="install-dialog__progress">
        <li v-for="item in installs" :key="`${item.provider}-${item.id}`">
          <span>{{ item.name }}</span>
          <progress max="100" :value="item.percent ?? undefined" :aria-label="item.name" />
          <span>{{ progressText(item) }}</span>
        </li>
      </ul>

      <div class="install-dialog__filters">
        <input
          v-model="search"
          class="vs-input"
          type="search"
          :aria-label="t('ui.home.search')"
          :placeholder="t('ui.home.search')"
        />
        <select
          v-if="providers.length > 1"
          v-model="provider"
          class="vs-select"
          :aria-label="t('ui.library.install.store')"
        >
          <option value="">{{ t('ui.library.install.allStores') }}</option>
          <option v-for="id in providers" :key="id" :value="id">{{ store(id) }}</option>
        </select>
      </div>

      <div v-if="loading" :aria-label="t('ui.home.install.loading')">
        <LoadingSkeleton v-for="index in 4" :key="index" height="44px" />
      </div>
      <ul v-else-if="matching.length" class="install-dialog__list">
        <li v-for="game in matching.slice(0, RESULT_LIMIT)" :key="`${game.provider}-${game.id}`">
          <span>
            {{ game.name }}
            <small>{{ store(game.provider) }}</small>
          </span>
          <AppButton
            size="compact"
            icon="download"
            :label="t('ui.library.install.action')"
            :aria-label="t('ui.library.install.actionLabel', { name: game.name })"
            :busy="opening === `${game.provider}:${game.id}`"
            @click="install(game)"
          />
        </li>
      </ul>
      <p v-else-if="!error">
        {{ t(games.length ? 'ui.home.no_match' : 'ui.library.install.empty') }}
      </p>
      <p v-if="matching.length > RESULT_LIMIT">
        {{ t('ui.library.install.more', { shown: RESULT_LIMIT, total: matching.length }) }}
      </p>
    </div>
  </ConfirmDialog>
</template>

<style scoped>
.install-dialog__body {
  display: grid;
  gap: var(--vs-space-16);
}

.install-dialog__filters {
  display: flex;
  gap: var(--vs-space-8);
}

.install-dialog__filters .vs-select {
  flex: 0 0 9rem;
}

.install-dialog__list,
.install-dialog__progress {
  display: grid;
  padding: 0;
  margin: 0;
  list-style: none;
}

.install-dialog__list {
  max-height: 40vh;
  overflow-y: auto;
}

.install-dialog__list li {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: var(--vs-space-12);
  min-height: 48px;
  border-bottom: 1px solid var(--vs-color-border-subtle);
}

.install-dialog__list small {
  display: block;
  color: var(--vs-color-text-secondary);
}

.install-dialog__progress li {
  display: grid;
  grid-template-columns: minmax(0, 1fr) minmax(0, 1fr) 4.5rem;
  align-items: center;
  gap: var(--vs-space-12);
}

.install-dialog__progress span:last-child {
  text-align: end;
}

.install-dialog__body p {
  margin: 0;
  color: var(--vs-color-text-secondary);
}
</style>
