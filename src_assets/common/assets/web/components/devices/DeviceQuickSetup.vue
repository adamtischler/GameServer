<script setup lang="ts">
import { computed, ref } from 'vue';
import { useI18n } from 'vue-i18n';

import type { ClientDeviceDraft } from '@/components/devices/ClientSettingsEditor.vue';
import { AppButton, SettingRow } from '@/components/ui';
import {
  applyDevicePreset,
  copyDeviceSettings,
  currentDevicePreset,
  devicePresets,
} from '@/configs/devicePresets';

const props = defineProps<{
  modelValue: ClientDeviceDraft;
  others: Array<{ uuid: string; name: string; draft: ClientDeviceDraft }>;
  /** Presets give the device its own screen, which not every host can make. */
  presetsSupported: boolean;
  /** The full editor below has its own name field and save buttons. */
  compact: boolean;
  busy: boolean;
  controlIdPrefix: string;
}>();
const emit = defineEmits<{
  'update:modelValue': [value: ClientDeviceDraft];
  save: [];
  cancel: [];
}>();

const { t } = useI18n();
const current = computed(() => currentDevicePreset(props.modelValue));
const source = ref('');

function copy(): void {
  const other = props.others.find((item) => item.uuid === source.value);
  if (other) emit('update:modelValue', copyDeviceSettings(other.draft, props.modelValue));
}

function rename(event: Event): void {
  emit('update:modelValue', {
    ...props.modelValue,
    name: (event.target as HTMLInputElement).value,
  });
}
</script>

<template>
  <form class="device-quick" @submit.prevent="emit('save')">
    <SettingRow
      v-if="!compact"
      :label="t('pin.device_name')"
      :control-id="`${controlIdPrefix}-quick-name`"
    >
      <input
        :id="`${controlIdPrefix}-quick-name`"
        class="vs-input"
        maxlength="96"
        autocomplete="off"
        required
        :value="modelValue.name"
        :disabled="busy"
        @input="rename"
      />
    </SettingRow>

    <fieldset v-if="presetsSupported">
      <legend>{{ t('ui.devices.quick.title') }}</legend>
      <p>{{ t('ui.devices.quick.description') }}</p>
      <div class="device-quick__presets">
        <label v-for="preset in devicePresets" :key="preset.id">
          <input
            type="radio"
            :name="`${controlIdPrefix}-preset`"
            :checked="current === preset.id"
            :disabled="busy"
            @change="emit('update:modelValue', applyDevicePreset(modelValue, preset.id))"
          />
          <span>
            <strong>{{ t(`ui.devices.quick.preset.${preset.id}.label`) }}</strong>
            <small>{{ t(`ui.devices.quick.preset.${preset.id}.description`) }}</small>
          </span>
        </label>
      </div>
      <p v-if="!current">{{ t('ui.devices.quick.custom') }}</p>
    </fieldset>

    <SettingRow
      v-if="others.length"
      :label="t('ui.devices.quick.copy')"
      :description="t('ui.devices.quick.copy_description')"
      :control-id="`${controlIdPrefix}-copy`"
    >
      <div class="device-quick__copy">
        <select :id="`${controlIdPrefix}-copy`" v-model="source" class="vs-select" :disabled="busy">
          <option value="">{{ t('ui.devices.quick.copy_choose') }}</option>
          <option v-for="other in others" :key="other.uuid" :value="other.uuid">
            {{ other.name }}
          </option>
        </select>
        <AppButton
          :label="t('ui.devices.quick.copy_action')"
          :disabled="busy || !source"
          @click="copy"
        />
      </div>
    </SettingRow>

    <div v-if="!compact" class="device-quick__actions">
      <AppButton :label="t('_common.cancel')" :disabled="busy" @click="emit('cancel')" />
      <AppButton type="submit" variant="primary" :label="t('ui.devices.quick.save')" :busy="busy" />
    </div>
  </form>
</template>

<style scoped>
.device-quick {
  display: grid;
  gap: var(--vs-space-16);
  padding: var(--vs-space-16) 0;
}

.device-quick fieldset {
  min-width: 0;
  padding: 0;
  margin: 0;
  border: 0;
}

.device-quick legend {
  padding: 0;
  font-weight: 600;
}

.device-quick p {
  margin: var(--vs-space-4) 0 0;
  color: var(--vs-color-text-secondary);
}

.device-quick__presets {
  display: grid;
  grid-template-columns: repeat(auto-fill, minmax(min(15rem, 100%), 1fr));
  gap: var(--vs-space-8);
  margin-top: var(--vs-space-12);
}

.device-quick__presets label {
  display: flex;
  align-items: start;
  gap: var(--vs-space-12);
  padding: var(--vs-space-12);
  border: 1px solid var(--vs-color-border-subtle);
  border-radius: var(--vs-radius-control);
  cursor: pointer;
}

.device-quick__presets label:has(input:checked) {
  border-color: var(--vs-color-accent-default);
}

.device-quick__presets small {
  display: block;
  margin-top: var(--vs-space-4);
  color: var(--vs-color-text-secondary);
}

.device-quick__copy,
.device-quick__actions {
  display: flex;
  gap: var(--vs-space-8);
}

.device-quick__actions {
  justify-content: flex-end;
}
</style>
