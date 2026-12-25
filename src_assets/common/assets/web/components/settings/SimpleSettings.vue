<script setup lang="ts">
import { computed, ref } from 'vue';
import { useI18n } from 'vue-i18n';
import { RouterLink } from 'vue-router';

import {
  recommendedPatch,
  simpleSettingAvailable,
  simpleSettingGroups,
  type SettingValues,
  type SimpleSetting,
} from '@/configs/simpleSettings';
import { AppButton, HelpTip, SettingRow, UiIcon } from '@/components/ui';

const props = defineProps<{
  values: SettingValues;
  platform: string;
  virtualDisplayUsable: boolean;
}>();

const emit = defineEmits<{ change: [patch: SettingValues] }>();

const { t } = useI18n();
const openHelp = ref(new Set<string>());

const groups = computed(() =>
  simpleSettingGroups
    .map((group) => ({
      ...group,
      settings: group.settings.filter((setting) =>
        simpleSettingAvailable(setting, props.platform, props.values),
      ),
    }))
    .filter((group) => group.settings.length),
);

const pendingRecommendations = computed(() =>
  recommendedPatch(props.platform, props.values, props.virtualDisplayUsable),
);
const usesRecommended = computed(() => Object.keys(pendingRecommendations.value).length === 0);

function copy(setting: SimpleSetting, part: string): string {
  return t(`ui.settings.simple.items.${setting.id}.${part}`);
}

function blocked(setting: SimpleSetting): boolean {
  return Boolean(setting.needsVirtualDisplay && !props.virtualDisplayUsable);
}

function isOn(setting: SimpleSetting): boolean {
  return !blocked(setting) && setting.isOn(props.values);
}

function differs(setting: SimpleSetting): boolean {
  return !blocked(setting) && setting.isOn(props.values) !== setting.recommended;
}

function toggleHelp(id: string, open: boolean): void {
  const next = new Set(openHelp.value);
  if (open) next.add(id);
  else next.delete(id);
  openHelp.value = next;
}

function change(setting: SimpleSetting, event: Event): void {
  emit('change', setting.patch((event.target as HTMLInputElement).checked, props.values));
}
</script>

<template>
  <div class="simple-settings">
    <header class="simple-settings__heading">
      <div>
        <h2>{{ t('ui.settings.simple.title') }}</h2>
        <p>{{ t('ui.settings.simple.description') }}</p>
      </div>
      <p v-if="usesRecommended" class="simple-settings__recommended" role="status">
        <UiIcon name="check-circle" :size="16" aria-hidden="true" />
        {{ t('ui.settings.simple.all_recommended') }}
      </p>
      <AppButton
        v-else
        variant="secondary"
        :label="t('ui.settings.simple.use_recommended')"
        @click="emit('change', pendingRecommendations)"
      />
    </header>

    <section v-for="group in groups" :key="group.id" :aria-labelledby="`simple-group-${group.id}`">
      <h3 :id="`simple-group-${group.id}`">
        {{ t(`ui.settings.simple.groups.${group.id}`) }}
      </h3>
      <div class="vs-settings-group">
        <SettingRow
          v-for="setting in group.settings"
          :key="setting.id"
          :label="copy(setting, 'label')"
          :control-id="`simple-${setting.id}`"
          :disabled="blocked(setting)"
        >
          <template #description>
            <span :id="`simple-${setting.id}-summary`">{{ copy(setting, 'summary') }}</span>
            <span v-if="blocked(setting)" class="simple-settings__note">
              {{ t('ui.settings.simple.virtual_unavailable') }}
            </span>
            <span v-else-if="setting.warnWhenOn && isOn(setting)" class="simple-settings__warning">
              {{ copy(setting, 'warning') }}
            </span>
            <span v-else-if="differs(setting)" class="simple-settings__note">
              {{
                t('ui.settings.simple.recommended', {
                  state: t(`ui.settings.simple.${setting.recommended ? 'on' : 'off'}`),
                })
              }}
            </span>
            <div
              v-show="openHelp.has(setting.id)"
              :id="`simple-${setting.id}-help`"
              class="simple-settings__help"
            >
              <strong>{{ t('ui.help.what') }}</strong>
              <p>{{ copy(setting, 'what') }}</p>
              <strong>{{ t('ui.help.when') }}</strong>
              <p>{{ copy(setting, 'when') }}</p>
            </div>
          </template>
          <HelpTip
            :topic="copy(setting, 'label')"
            :open="openHelp.has(setting.id)"
            :controls="`simple-${setting.id}-help`"
            @update:open="toggleHelp(setting.id, $event)"
          />
          <label class="vs-switch">
            <input
              :id="`simple-${setting.id}`"
              type="checkbox"
              role="switch"
              :checked="isOn(setting)"
              :disabled="blocked(setting)"
              :aria-describedby="`simple-${setting.id}-summary`"
              @change="change(setting, $event)"
            />
            <span class="vs-switch__track" aria-hidden="true" />
          </label>
        </SettingRow>
      </div>
    </section>

    <RouterLink class="simple-settings__devices" to="/devices">
      <UiIcon name="devices" :size="20" aria-hidden="true" />
      <span>
        <strong>{{ t('ui.settings.simple.devices.title') }}</strong>
        <span>{{ t('ui.settings.simple.devices.description') }}</span>
      </span>
      <UiIcon name="chevron-right" :size="20" aria-hidden="true" />
    </RouterLink>
  </div>
</template>

<style scoped>
.simple-settings {
  display: grid;
  max-width: 820px;
  gap: var(--vs-space-24);
}

.simple-settings__heading {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: space-between;
  gap: var(--vs-space-12);
}

.simple-settings__heading h2,
.simple-settings h3 {
  margin: 0;
}

.simple-settings__heading h2 {
  font-size: var(--vs-type-size-panel);
  line-height: var(--vs-type-line-height-panel);
}

.simple-settings__heading p {
  margin: var(--vs-space-4) 0 0;
  color: var(--vs-color-text-secondary);
}

.simple-settings__heading .simple-settings__recommended {
  display: flex;
  align-items: center;
  gap: var(--vs-space-8);
  margin: 0;
}

.simple-settings h3 {
  margin-bottom: var(--vs-space-12);
  font-size: 16px;
  line-height: 24px;
}

.simple-settings :deep(.vs-setting-row__control) {
  display: flex;
  align-items: center;
  justify-content: flex-end;
  gap: var(--vs-space-16);
}

.simple-settings :deep(.vs-setting-row) {
  align-items: start;
}

.simple-settings__note,
.simple-settings__warning {
  display: block;
  margin-top: var(--vs-space-4);
}

.simple-settings__warning {
  color: var(--vs-color-status-warning);
}

.simple-settings__help {
  padding: var(--vs-space-12) var(--vs-space-16);
  margin-top: var(--vs-space-12);
  border-radius: var(--vs-radius-control);
  background: var(--vs-color-bg-subtle);
}

.simple-settings__help strong {
  color: var(--vs-color-text-primary);
  font-weight: var(--vs-type-weight-medium);
}

.simple-settings__help p {
  margin: 0 0 var(--vs-space-8);
}

.simple-settings__help p:last-child {
  margin-bottom: 0;
}

.simple-settings__devices {
  display: grid;
  grid-template-columns: auto minmax(0, 1fr) auto;
  align-items: center;
  gap: var(--vs-space-16);
  padding: var(--vs-space-16) var(--vs-space-20);
  border: 1px solid var(--vs-color-border-subtle);
  border-radius: var(--vs-radius-card);
  color: var(--vs-color-text-primary);
  background: var(--vs-color-bg-surface);
  text-decoration: none;
}

.simple-settings__devices:hover {
  border-color: var(--vs-color-border-strong);
}

.simple-settings__devices strong,
.simple-settings__devices span span {
  display: block;
}

.simple-settings__devices span span {
  color: var(--vs-color-text-secondary);
}
</style>
