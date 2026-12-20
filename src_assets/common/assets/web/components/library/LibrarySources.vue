<script setup lang="ts">
import { computed, onMounted, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';

import { AppButton } from '@/components/ui';
import SourceGamesDialog from '@/components/library/SourceGamesDialog.vue';
import ProviderMark from '@/components/library/ProviderMark.vue';
import type { AppRecord } from '@/services/apps';
import {
  fetchSourceStatus,
  setSourceAutoSync,
  SOURCE_NAMES,
  type LibrarySourceId,
  type SourceStatus,
} from '@/services/librarySources';

const props = defineProps<{ sources: LibrarySourceId[]; apps: AppRecord[] }>();
const emit = defineEmits<{ changed: [] }>();
const { t } = useI18n();

const statuses = ref<Partial<Record<LibrarySourceId, SourceStatus>>>({});
const busy = ref<LibrarySourceId | ''>('');
const failed = ref<LibrarySourceId | ''>('');
const dialogOpen = ref(false);
const dialogSource = ref<SourceStatus | null>(null);

const cards = computed(() =>
  props.sources
    .map((id) => statuses.value[id])
    .filter((status): status is SourceStatus => Boolean(status)),
);

function inLibrary(id: LibrarySourceId): number {
  const key = id === 'steam' ? 'steam-id' : 'xbox-aumid';
  return props.apps.filter((app) => typeof app[key] === 'string' && app[key]).length;
}

function summary(source: SourceStatus): string {
  if (!source.available) return t(`ui.library.sources.unavailable.${source.id}`);
  const counts = t('ui.library.sources.counts', {
    library: inLibrary(source.id),
    installed: source.installedCount,
  });
  if (!source.enabled || !source.autoSync) return `${counts} · ${t('ui.library.sources.manual')}`;
  if (!source.allInstalled) return `${counts} · ${t('ui.library.sources.recentOnly')}`;
  return `${counts} · ${t('ui.library.sources.automatic')}`;
}

async function load(): Promise<void> {
  // A source that cannot report (older host, provider off on this platform) is simply not shown.
  const results = await Promise.allSettled(props.sources.map((id) => fetchSourceStatus(id)));
  const next: Partial<Record<LibrarySourceId, SourceStatus>> = {};
  results.forEach((result, index) => {
    if (result.status === 'fulfilled') next[props.sources[index]] = result.value;
  });
  statuses.value = next;
}

async function toggle(source: SourceStatus, on: boolean): Promise<void> {
  busy.value = source.id;
  failed.value = '';
  try {
    await setSourceAutoSync(source.id, on);
    await load();
    emit('changed');
  } catch {
    failed.value = source.id;
  } finally {
    busy.value = '';
  }
}

function choose(source: SourceStatus): void {
  dialogSource.value = source;
  dialogOpen.value = true;
}

async function afterSave(): Promise<void> {
  await load();
  emit('changed');
}

watch(
  () => props.sources.join(','),
  () => void load(),
);
onMounted(() => void load());
defineExpose({ load });
</script>

<template>
  <section v-if="cards.length" class="library-sources" :aria-label="t('ui.library.sources.region')">
    <article v-for="source in cards" :key="source.id" class="source-card">
      <span class="source-card__logo" :class="`source-card__logo--${source.id}`" aria-hidden="true">
        <ProviderMark :provider="source.id" />
      </span>
      <div class="source-card__copy">
        <h2>{{ SOURCE_NAMES[source.id] }}</h2>
        <p>{{ summary(source) }}</p>
        <p v-if="failed === source.id" class="source-card__error" role="alert">
          {{ t('ui.library.sources.saveFailed', { source: SOURCE_NAMES[source.id] }) }}
        </p>
      </div>
      <div v-if="source.available" class="source-card__actions">
        <label class="source-card__toggle" :title="t('ui.library.sources.autoHint')">
          <span class="vs-switch">
            <input
              type="checkbox"
              :checked="source.enabled && source.autoSync"
              :disabled="busy === source.id"
              :aria-label="t('ui.library.sources.autoLabel', { source: SOURCE_NAMES[source.id] })"
              @change="toggle(source, ($event.target as HTMLInputElement).checked)"
            />
            <span class="vs-switch__track" aria-hidden="true" />
          </span>
          <span>{{ t('ui.library.sources.auto') }}</span>
        </label>
        <AppButton
          size="compact"
          variant="secondary"
          :label="t('ui.library.sources.choose')"
          :aria-label="t('ui.library.sources.chooseLabel', { source: SOURCE_NAMES[source.id] })"
          @click="choose(source)"
        />
      </div>
    </article>
    <SourceGamesDialog v-model:open="dialogOpen" :source="dialogSource" @saved="afterSave" />
  </section>
</template>

<style scoped>
.library-sources {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(min(100%, 22rem), 1fr));
  gap: var(--vs-space-12);
}

.source-card {
  display: grid;
  grid-template-columns: auto minmax(0, 1fr);
  align-items: center;
  gap: var(--vs-space-12) var(--vs-space-16);
  padding: var(--vs-space-16);
  border: var(--vs-border-width) solid var(--vs-color-border-subtle);
  border-radius: var(--vs-radius-card);
  background: var(--vs-color-bg-surface);
}

.source-card__logo {
  display: grid;
  inline-size: 2.75rem;
  block-size: 2.75rem;
  place-items: center;
  border-radius: var(--vs-radius-control);
  color: #fff;
}

.source-card__logo :deep(svg) {
  inline-size: 1.5rem;
  block-size: 1.5rem;
  fill: currentColor;
}

.source-card__logo--steam {
  background: linear-gradient(135deg, #1b2838, #2a475e);
}

.source-card__logo--xbox {
  background: #107c10;
}

.source-card__copy {
  min-inline-size: 0;
}

.source-card__copy h2 {
  margin: 0;
  font-size: var(--vs-type-size-control);
  font-weight: var(--vs-type-weight-medium);
}

.source-card__copy p {
  margin: var(--vs-space-2) 0 0;
  color: var(--vs-color-text-secondary);
  font-size: var(--vs-type-size-helper);
}

.source-card__copy .source-card__error {
  color: var(--vs-color-status-danger-text, var(--vs-color-text-primary));
}

.source-card__actions {
  display: flex;
  flex-wrap: wrap;
  grid-column: 1 / -1;
  align-items: center;
  justify-content: space-between;
  gap: var(--vs-space-12);
  padding-block-start: var(--vs-space-12);
  border-block-start: var(--vs-border-width) solid var(--vs-color-border-subtle);
}

.source-card__toggle {
  display: inline-flex;
  align-items: center;
  gap: var(--vs-space-8);
  font-size: var(--vs-type-size-helper);
  cursor: pointer;
}
</style>
