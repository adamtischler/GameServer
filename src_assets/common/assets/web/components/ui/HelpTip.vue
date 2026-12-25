<script setup lang="ts">
// A "?" button that shows and hides a longer explanation. The text is placed by
// the caller (normally under the setting) so it never covers other controls.
import { useI18n } from 'vue-i18n';

defineProps<{ topic: string; open: boolean; controls: string }>();
defineEmits<{ 'update:open': [value: boolean] }>();

const { t } = useI18n();
</script>

<template>
  <button
    class="vs-help-tip"
    type="button"
    :aria-label="t('ui.help.about', { topic })"
    :title="t('ui.help.about', { topic })"
    :aria-expanded="open"
    :aria-controls="controls"
    @click="$emit('update:open', !open)"
  >
    <span aria-hidden="true">?</span>
  </button>
</template>

<style scoped>
.vs-help-tip {
  display: inline-grid;
  inline-size: 24px;
  block-size: 24px;
  flex: none;
  place-items: center;
  padding: 0;
  border: 1px solid var(--vs-color-border-strong);
  border-radius: 50%;
  color: var(--vs-color-text-secondary);
  background: transparent;
  font-size: 13px;
  font-weight: var(--vs-type-weight-medium);
  line-height: 1;
  cursor: pointer;
}

.vs-help-tip:hover,
.vs-help-tip[aria-expanded='true'] {
  border-color: var(--vs-color-accent-default);
  color: var(--vs-color-accent-default);
}
</style>
