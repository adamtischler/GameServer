<script setup lang="ts">
// Letters for searching with only a controller in hand.
import { useI18n } from 'vue-i18n';

const model = defineModel<string>({ required: true });
defineEmits<{ close: [] }>();

const { t } = useI18n();
const keys = [...'abcdefghijklmnopqrstuvwxyz0123456789'];
</script>

<template>
  <div class="home-keyboard" role="group" :aria-label="t('ui.home.keyboard.label')">
    <button v-for="key in keys" :key="key" type="button" data-nav @click="model += key">
      {{ key.toUpperCase() }}
    </button>
    <button type="button" data-nav class="home-keyboard__wide" @click="model += ' '">
      {{ t('ui.home.keyboard.space') }}
    </button>
    <button type="button" data-nav class="home-keyboard__wide" @click="model = model.slice(0, -1)">
      {{ t('ui.home.keyboard.delete') }}
    </button>
    <button type="button" data-nav class="home-keyboard__wide" @click="$emit('close')">
      {{ t('ui.home.keyboard.done') }}
    </button>
  </div>
</template>

<style scoped>
.home-keyboard {
  display: grid;
  grid-template-columns: repeat(12, minmax(0, 1fr));
  gap: 8px;
  max-width: 860px;
}

.home-keyboard button {
  min-height: 48px;
  border: 0;
  border-radius: 8px;
  color: var(--vs-color-text-primary);
  background: var(--vs-color-bg-subtle);
  font: inherit;
}

.home-keyboard__wide {
  grid-column: span 4;
}
</style>
