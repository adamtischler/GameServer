<script setup lang="ts">
import { computed, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';

import { ApiError, apiPost } from '@/api/client';
import { ConfirmDialog, InlineAlert } from '@/components/ui';
import { appName, type AppRecord } from '@/services/apps';
import {
  allCollections,
  MAX_COLLECTION_NAME,
  membership,
  membershipChanges,
  ownCollections,
  steamCollections,
} from '@/utils/collections';

const props = defineProps<{ open: boolean; apps: AppRecord[]; library: AppRecord[] }>();
const emit = defineEmits<{ 'update:open': [value: boolean]; saved: [] }>();

const { locale, t } = useI18n();
const choices = ref(new Map<string, boolean>());
const added = ref<string[]>([]);
const newName = ref('');
const busy = ref(false);
const error = ref('');

const collections = computed(() => [
  ...new Set([...allCollections(props.library, locale.value), ...added.value]),
]);
const fromSteam = computed(() => [...new Set(props.apps.flatMap(steamCollections))]);
const title = computed(() =>
  props.apps.length === 1
    ? t('ui.library.collections.titleOne', { name: appName(props.apps[0]) })
    : t('ui.library.collections.titleMany', { count: props.apps.length }),
);

watch(
  () => props.open,
  (open) => {
    if (!open) return;
    choices.value = new Map();
    added.value = [];
    newName.value = '';
    error.value = '';
  },
);

function checked(name: string): boolean {
  return choices.value.get(name) ?? membership(props.apps, name) === 'all';
}

function mixed(name: string): boolean {
  return !choices.value.has(name) && membership(props.apps, name) === 'some';
}

function choose(name: string, value: boolean): void {
  choices.value = new Map(choices.value).set(name, value);
}

/** A collection only Steam manages for every chosen game cannot be left here. */
function onlySteam(name: string): boolean {
  return props.apps.every(
    (app) => steamCollections(app).includes(name) && !ownCollections(app).includes(name),
  );
}

function addNew(): boolean {
  const name = newName.value.trim();
  if (!name) return true;
  if (name.length > MAX_COLLECTION_NAME) {
    error.value = t('ui.library.collections.tooLong', { count: MAX_COLLECTION_NAME });
    return false;
  }
  if (!collections.value.includes(name)) added.value = [...added.value, name];
  choose(name, true);
  newName.value = '';
  return true;
}

async function save(): Promise<void> {
  // Saving with a typed name still in the box means the user wants it.
  if (busy.value || !addNew()) return;
  const changes = membershipChanges(props.apps, choices.value);
  if (!Object.keys(changes).length) {
    emit('update:open', false);
    return;
  }
  busy.value = true;
  error.value = '';
  try {
    await apiPost('/api/apps/collections', { apps: changes });
    emit('update:open', false);
    emit('saved');
  } catch (cause) {
    const detail = cause instanceof ApiError ? (cause.payload as { error?: unknown })?.error : '';
    error.value =
      typeof detail === 'string' && detail ? detail : t('ui.library.collections.failed');
  } finally {
    busy.value = false;
  }
}
</script>

<template>
  <ConfirmDialog
    :open="open"
    :title="title"
    :description="t('ui.library.collections.description')"
    :confirm-label="t('_common.save')"
    :cancel-label="t('_common.cancel')"
    :busy="busy"
    :close-on-confirm="false"
    @update:open="emit('update:open', $event)"
    @confirm="save"
  >
    <div class="collections-dialog">
      <fieldset v-if="collections.length">
        <legend class="vs-sr-only">{{ t('ui.library.collections.label') }}</legend>
        <label v-for="name in collections" :key="name">
          <input
            type="checkbox"
            :checked="onlySteam(name) || checked(name)"
            :indeterminate="mixed(name)"
            :disabled="busy || onlySteam(name)"
            @change="choose(name, ($event.target as HTMLInputElement).checked)"
          />
          <span>{{ name }}</span>
          <small v-if="onlySteam(name)">{{ t('ui.library.collections.fromSteam') }}</small>
        </label>
      </fieldset>
      <p v-if="fromSteam.length">{{ t('ui.library.collections.steamHint') }}</p>
      <label class="collections-dialog__new">
        <span>{{ t('ui.library.collections.newLabel') }}</span>
        <input
          v-model="newName"
          class="vs-input"
          :maxlength="MAX_COLLECTION_NAME"
          :placeholder="t('ui.library.collections.newPlaceholder')"
          :disabled="busy"
          @keydown.enter.prevent="addNew"
        />
      </label>
      <InlineAlert v-if="error" tone="danger" :title="error" announce="assertive" />
    </div>
  </ConfirmDialog>
</template>

<style scoped>
.collections-dialog {
  display: grid;
  gap: var(--vs-space-16);
}

.collections-dialog fieldset {
  display: grid;
  max-height: 40vh;
  padding: 0;
  margin: 0;
  overflow-y: auto;
  border: 0;
}

.collections-dialog fieldset label {
  display: flex;
  align-items: center;
  gap: var(--vs-space-12);
  min-height: 40px;
}

.collections-dialog small,
.collections-dialog p {
  margin: 0;
  color: var(--vs-color-text-secondary);
}

.collections-dialog small {
  margin-inline-start: auto;
}

.collections-dialog__new {
  display: grid;
  gap: var(--vs-space-8);
}
</style>
