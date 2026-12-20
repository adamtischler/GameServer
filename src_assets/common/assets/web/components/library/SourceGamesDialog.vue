<script setup lang="ts">
import { computed, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';

import { ConfirmDialog, InlineAlert, LoadingSkeleton, UiIcon } from '@/components/ui';
import {
  applySourceChoice,
  fetchSourceGames,
  SOURCE_NAMES,
  type SourceGame,
  type SourceStatus,
} from '@/services/librarySources';

const props = defineProps<{ source: SourceStatus | null }>();
const open = defineModel<boolean>('open', { required: true });
const emit = defineEmits<{ saved: [] }>();
const { t } = useI18n();

const games = ref<SourceGame[]>([]);
const chosen = ref(new Set<string>());
const keepInSync = ref(true);
const search = ref('');
const loading = ref(false);
const busy = ref(false);
const error = ref('');
const failedArt = ref(new Set<string>());

const name = computed(() => (props.source ? SOURCE_NAMES[props.source.id] : ''));
const shown = computed(() => {
  const query = search.value.trim().toLocaleLowerCase();
  const sorted = [...games.value].sort((left, right) => left.name.localeCompare(right.name));
  return query ? sorted.filter((game) => game.name.toLocaleLowerCase().includes(query)) : sorted;
});
const chosenCount = computed(() => games.value.filter((game) => chosen.value.has(game.id)).length);

watch(open, async (isOpen) => {
  if (!isOpen || !props.source) return;
  error.value = '';
  search.value = '';
  // On unless the user already set this source up and chose to sync by hand.
  keepInSync.value =
    props.source.autoSync || !props.source.enabled || !props.source.exclusions.length;
  loading.value = true;
  try {
    games.value = await fetchSourceGames(props.source.id);
    chosen.value = new Set(games.value.filter((game) => !game.excluded).map((game) => game.id));
  } catch {
    games.value = [];
    error.value = t('ui.library.sources.loadGamesFailed', { source: name.value });
  } finally {
    loading.value = false;
  }
});

function toggle(id: string): void {
  const next = new Set(chosen.value);
  if (next.has(id)) next.delete(id);
  else next.add(id);
  chosen.value = next;
}

/** Selects or clears every game the search currently shows. */
function setAll(value: boolean): void {
  const next = new Set(chosen.value);
  for (const game of shown.value) {
    if (value) next.add(game.id);
    else next.delete(game.id);
  }
  chosen.value = next;
}

function initials(text: string): string {
  return text
    .split(/\s+/u)
    .filter(Boolean)
    .slice(0, 2)
    .map((part) => Array.from(part)[0])
    .join('')
    .toLocaleUpperCase();
}

async function save(): Promise<void> {
  const source = props.source;
  if (!source || busy.value) return;
  busy.value = true;
  error.value = '';
  try {
    const installedIds = new Set(games.value.map((game) => game.id.toLowerCase()));
    // Removed games that are not installed right now stay removed for when they come back.
    const kept = source.exclusions.filter(
      (entry) => entry.id && !installedIds.has(entry.id.toLowerCase()),
    );
    const removed = games.value
      .filter((game) => !chosen.value.has(game.id))
      .map((game) => ({ id: game.id, name: game.name }));
    await applySourceChoice(source.id, [...kept, ...removed], keepInSync.value);
    open.value = false;
    emit('saved');
  } catch {
    error.value = t('ui.library.sources.saveFailed', { source: name.value });
  } finally {
    busy.value = false;
  }
}
</script>

<template>
  <ConfirmDialog
    v-model:open="open"
    :title="t('ui.library.sources.chooseTitle', { source: name })"
    :description="t('ui.library.sources.chooseDescription', { source: name })"
    :confirm-label="t('ui.library.sources.save')"
    :cancel-label="t('_common.cancel')"
    :busy-label="t('ui.library.sources.saving')"
    :busy="busy"
    :close-on-confirm="false"
    @confirm="save"
  >
    <div class="source-games">
      <InlineAlert v-if="error" tone="danger" :title="error" announce="assertive" />

      <div class="source-games__tools">
        <label class="source-games__search">
          <span class="vs-sr-only">{{ t('ui.library.sources.searchLabel') }}</span>
          <UiIcon name="search" :size="16" aria-hidden="true" />
          <input
            v-model="search"
            class="vs-input"
            type="search"
            :placeholder="t('ui.library.sources.searchLabel')"
          />
        </label>
        <button type="button" class="source-games__link" @click="setAll(true)">
          {{ t('ui.library.sources.selectAll') }}
        </button>
        <button type="button" class="source-games__link" @click="setAll(false)">
          {{ t('ui.library.sources.selectNone') }}
        </button>
      </div>

      <div v-if="loading" class="source-games__list" aria-hidden="true">
        <LoadingSkeleton v-for="index in 5" :key="index" height="3rem" />
      </div>
      <p v-else-if="!games.length && !error" class="source-games__empty">
        {{ t('ui.library.sources.noGames', { source: name }) }}
      </p>
      <ul
        v-else
        class="source-games__list"
        :aria-label="t('ui.library.sources.listLabel', { source: name })"
      >
        <li v-for="game in shown" :key="game.id">
          <label class="source-game" :class="{ 'source-game--off': !chosen.has(game.id) }">
            <span class="source-game__art" aria-hidden="true">
              <img
                v-if="game.artwork && !failedArt.has(game.id)"
                :src="game.artwork"
                alt=""
                loading="lazy"
                @error="failedArt = new Set([...failedArt, game.id])"
              />
              <span v-else>{{ initials(game.name) }}</span>
            </span>
            <span class="source-game__name">{{ game.name }}</span>
            <span class="vs-switch">
              <input type="checkbox" :checked="chosen.has(game.id)" @change="toggle(game.id)" />
              <span class="vs-switch__track" aria-hidden="true" />
            </span>
          </label>
        </li>
      </ul>

      <div class="source-games__footer">
        <span class="source-games__count" role="status">
          {{ t('ui.library.sources.chosenCount', { count: chosenCount, total: games.length }) }}
        </span>
        <label class="source-games__sync">
          <span class="vs-switch">
            <input v-model="keepInSync" type="checkbox" />
            <span class="vs-switch__track" aria-hidden="true" />
          </span>
          <span>{{ t('ui.library.sources.keepInSync') }}</span>
        </label>
      </div>
    </div>
  </ConfirmDialog>
</template>

<style>
.vs-dialog:has(.source-games) .vs-dialog__panel {
  inline-size: min(calc(100vw - 2rem), 640px);
}
</style>

<style scoped>
.source-games {
  display: grid;
  gap: var(--vs-space-12);
}

.source-games__tools {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: var(--vs-space-12);
}

.source-games__search {
  position: relative;
  flex: 1 1 14rem;
}

.source-games__search > svg {
  position: absolute;
  inset-block-start: 50%;
  inset-inline-start: var(--vs-space-12);
  color: var(--vs-color-text-muted);
  pointer-events: none;
  translate: 0 -50%;
}

.source-games__search .vs-input {
  padding-inline-start: var(--vs-space-40);
}

.source-games__link {
  padding: 0;
  border: 0;
  background: none;
  color: var(--vs-color-accent-default);
  font: inherit;
  font-size: var(--vs-type-size-helper);
  cursor: pointer;
}

.source-games__link:hover {
  text-decoration: underline;
}

.source-games__list {
  display: grid;
  gap: var(--vs-space-2);
  max-block-size: min(52vh, 28rem);
  margin: 0;
  padding: 0;
  overflow-y: auto;
  list-style: none;
}

.source-game {
  display: grid;
  grid-template-columns: 2.75rem minmax(0, 1fr) auto;
  align-items: center;
  gap: var(--vs-space-12);
  padding: var(--vs-space-8);
  border-radius: var(--vs-radius-control);
  cursor: pointer;
}

.source-game:hover {
  background: var(--vs-color-bg-subtle);
}

.source-game--off .source-game__art,
.source-game--off .source-game__name {
  opacity: 0.55;
}

.source-game__art {
  display: grid;
  inline-size: 2.75rem;
  block-size: 2.75rem;
  overflow: hidden;
  place-items: center;
  border-radius: var(--vs-radius-control);
  background: color-mix(in srgb, var(--vs-color-accent-default) 10%, var(--vs-color-bg-surface));
  color: var(--vs-color-text-secondary);
  font-size: var(--vs-type-size-helper);
  font-weight: var(--vs-type-weight-medium);
}

.source-game__art img {
  inline-size: 100%;
  block-size: 100%;
  object-fit: cover;
}

.source-game__name {
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.source-games__empty {
  margin: 0;
  padding: var(--vs-space-24) 0;
  color: var(--vs-color-text-muted);
  text-align: center;
}

.source-games__footer {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: space-between;
  gap: var(--vs-space-12);
  padding-block-start: var(--vs-space-12);
  border-block-start: var(--vs-border-width) solid var(--vs-color-border-subtle);
}

.source-games__count {
  color: var(--vs-color-text-secondary);
  font-size: var(--vs-type-size-helper);
}

.source-games__sync {
  display: inline-flex;
  align-items: center;
  gap: var(--vs-space-8);
  font-size: var(--vs-type-size-helper);
  cursor: pointer;
}
</style>
