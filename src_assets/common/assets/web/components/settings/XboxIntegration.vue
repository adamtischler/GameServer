<script setup lang="ts">
import { computed, onMounted, ref } from 'vue';
import { useI18n } from 'vue-i18n';

import { apiGet, apiPatch, apiPost } from '@/api/client';
import { AppButton, InlineAlert, SettingRow, StatusBadge, UiIcon } from '@/components/ui';

interface XboxGame {
  id: string;
  name: string;
  excluded?: boolean;
}

interface XboxStatus {
  enabled?: boolean;
  auto_sync?: boolean;
  autosync_remove_uninstalled?: boolean;
  catalog?: boolean;
  catalog_count?: number;
  games?: XboxGame[];
}

type Policy = 'xbox_auto_sync' | 'xbox_autosync_remove_uninstalled' | 'xbox_catalog';

const { t } = useI18n();
const status = ref<XboxStatus | null>(null);
const error = ref('');
const notice = ref('');
const busy = ref(false);

const games = computed(() =>
  [...(status.value?.games ?? [])].sort((left, right) => left.name.localeCompare(right.name)),
);

const policies = computed(() => [
  { key: 'xbox_auto_sync' as Policy, on: status.value?.auto_sync !== false, copy: 'autoSync' },
  {
    key: 'xbox_autosync_remove_uninstalled' as Policy,
    on: status.value?.autosync_remove_uninstalled !== false,
    copy: 'removeUninstalled',
  },
  { key: 'xbox_catalog' as Policy, on: status.value?.catalog !== false, copy: 'catalog' },
]);

async function load(): Promise<void> {
  try {
    status.value = await apiGet<XboxStatus>('/api/xbox/status');
    error.value = '';
  } catch {
    error.value = t('ui.integrations.xbox.statusFailed');
  }
}

async function change(patch: Record<string, unknown>): Promise<void> {
  busy.value = true;
  notice.value = '';
  try {
    await apiPatch('/api/config', patch as never);
    await load();
  } catch {
    error.value = t('ui.integrations.errors.providerUpdateFailed');
  } finally {
    busy.value = false;
  }
}

function setIncluded(game: XboxGame, included: boolean): void {
  const excluded = games.value
    .filter((item) => (item.id === game.id ? !included : item.excluded))
    .map(({ id, name }) => ({ id, name }));
  void change({ xbox_exclude_games: excluded });
}

async function sync(): Promise<void> {
  busy.value = true;
  notice.value = '';
  try {
    await apiPost('/api/xbox/force_sync');
    notice.value = t('ui.integrations.xbox.synced');
    await load();
  } catch {
    error.value = t('ui.integrations.xbox.syncFailed');
  } finally {
    busy.value = false;
  }
}

onMounted(load);
</script>

<template>
  <article class="xbox-integration" aria-labelledby="integration-xbox">
    <span class="xbox-integration__icon" aria-hidden="true"
      ><UiIcon name="gamepad" :size="20"
    /></span>
    <div class="xbox-integration__main">
      <div class="xbox-integration__title">
        <h2 id="integration-xbox">{{ t('ui.integrations.xbox.name') }}</h2>
        <StatusBadge
          v-if="status"
          :label="t(status.enabled ? '_common.enabled' : '_common.disabled')"
          :tone="status.enabled ? 'success' : 'neutral'"
          compact
        />
      </div>
      <p class="xbox-integration__description">{{ t('ui.integrations.xbox.description') }}</p>
      <InlineAlert v-if="error" tone="danger" :title="error" announce="assertive" />
      <InlineAlert v-else-if="notice" tone="success" :title="notice" announce="polite" />
      <template v-if="status?.enabled">
        <SettingRow
          v-for="policy in policies"
          :key="policy.key"
          :label="t(`ui.integrations.xbox.${policy.copy}`)"
          :description="t(`ui.integrations.xbox.${policy.copy}Description`)"
          :control-id="policy.key"
        >
          <label class="vs-switch">
            <input
              :id="policy.key"
              type="checkbox"
              :checked="policy.on"
              :disabled="busy"
              @change="change({ [policy.key]: ($event.target as HTMLInputElement).checked })"
            />
            <span class="vs-switch__track" aria-hidden="true" />
          </label>
        </SettingRow>
        <details class="xbox-games">
          <summary>{{ t('ui.integrations.xbox.games', { count: games.length }) }}</summary>
          <p v-if="!games.length">{{ t('ui.integrations.xbox.noGames') }}</p>
          <label v-for="game in games" :key="game.id">
            <input
              type="checkbox"
              :checked="!game.excluded"
              :disabled="busy"
              @change="setIncluded(game, ($event.target as HTMLInputElement).checked)"
            />
            {{ game.name }}
          </label>
        </details>
      </template>
    </div>
    <div class="xbox-integration__actions">
      <AppButton
        :label="
          t(status?.enabled ? 'ui.integrations.actions.disable' : 'ui.integrations.actions.enable')
        "
        variant="tertiary"
        size="compact"
        :disabled="!status || busy"
        @click="change({ xbox_enabled: !status?.enabled })"
      />
      <AppButton
        v-if="status?.enabled"
        icon="refresh"
        :label="t('ui.integrations.actions.rescan')"
        variant="secondary"
        size="compact"
        :busy="busy"
        :busy-label="t('ui.integrations.syncing')"
        @click="sync"
      />
    </div>
  </article>
</template>

<style scoped>
.xbox-integration {
  display: grid;
  grid-template-columns: auto minmax(0, 1fr) auto;
  align-items: start;
  gap: var(--vs-space-16);
  padding: var(--vs-space-16) var(--vs-space-20);
  border-top: var(--vs-border-width) solid var(--vs-color-border-subtle);
}

.xbox-integration__icon {
  display: grid;
  width: 2.5rem;
  height: 2.5rem;
  place-items: center;
  border-radius: var(--vs-radius-control);
  background: var(--vs-color-bg-subtle);
  color: var(--vs-color-text-secondary);
}

.xbox-integration__main {
  display: grid;
  min-width: 0;
  gap: var(--vs-space-4);
}

.xbox-integration__title,
.xbox-integration__actions {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: var(--vs-space-8);
}

.xbox-integration h2 {
  margin: 0;
  font-size: var(--vs-type-size-control);
}

.xbox-integration__description {
  margin: 0;
  color: var(--vs-color-text-secondary);
}

.xbox-games {
  margin-top: var(--vs-space-12);
}

.xbox-games summary {
  cursor: pointer;
}

.xbox-games label {
  display: flex;
  align-items: center;
  gap: var(--vs-space-12);
  min-height: 40px;
}
</style>
