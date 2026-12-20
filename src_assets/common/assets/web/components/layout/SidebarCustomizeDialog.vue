<script setup lang="ts">
// "Customize sidebar": per page Show / In More / Hidden, with Simple and Everything presets.
import { computed, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';

import { ConfirmDialog, UiIcon } from '@/components/ui';
import {
  NAV_GROUPS,
  NAV_PAGES,
  matchingPreset,
  presetPlacements,
  useNavigationStore,
  type NavPlacement,
  type NavPlacements,
  type NavPreset,
} from '@/stores/navigation';

const { t } = useI18n();
const navigation = useNavigationStore();
const draft = ref<NavPlacements>({ ...navigation.placements });
const draftPerformance = ref(navigation.homePerformance);
const activePreset = computed(() => matchingPreset(draft.value));
const placementOptions: NavPlacement[] = ['show', 'more', 'hidden'];
const presets: NavPreset[] = ['simple', 'everything'];

const groups = computed(() =>
  NAV_GROUPS.map((group) => ({ group, pages: NAV_PAGES.filter((page) => page.group === group) })),
);

watch(
  () => navigation.customizeOpen,
  (open) => {
    if (open) {
      draft.value = { ...navigation.placements };
      draftPerformance.value = navigation.homePerformance;
    }
  },
);

function applyPreset(preset: NavPreset): void {
  draft.value = presetPlacements(preset);
}

function save(): void {
  navigation.save(draft.value);
  navigation.setHomePerformance(draftPerformance.value);
}
</script>

<template>
  <ConfirmDialog
    v-model:open="navigation.customizeOpen"
    :title="t('ui.sidebar_prefs.title')"
    :description="t('ui.sidebar_prefs.description')"
    :confirm-label="t('ui.sidebar_prefs.save')"
    initial-focus="dialog"
    @confirm="save"
  >
    <div class="sidebar-prefs">
      <div
        class="sidebar-prefs__presets"
        role="group"
        :aria-label="t('ui.sidebar_prefs.presets_label')"
      >
        <button
          v-for="preset in presets"
          :key="preset"
          type="button"
          class="sidebar-prefs__preset"
          :aria-pressed="activePreset === preset"
          @click="applyPreset(preset)"
        >
          <strong>{{ t(`ui.sidebar_prefs.preset.${preset}.label`) }}</strong>
          <span>{{ t(`ui.sidebar_prefs.preset.${preset}.description`) }}</span>
        </button>
      </div>

      <section v-for="entry in groups" :key="entry.group" class="sidebar-prefs__group">
        <h3>{{ t(`ui.shell.${entry.group}`) }}</h3>
        <ul>
          <li v-for="page in entry.pages" :key="page.id" class="sidebar-prefs__row">
            <UiIcon :name="page.icon" :size="18" class="sidebar-prefs__icon" />
            <div class="sidebar-prefs__copy">
              <label :for="`sidebar-pref-${page.id}`">{{ t(page.labelKey) }}</label>
              <span>{{ t(page.descriptionKey) }}</span>
            </div>
            <span v-if="page.locked" class="sidebar-prefs__locked">{{
              t('ui.sidebar_prefs.always')
            }}</span>
            <select
              v-else
              :id="`sidebar-pref-${page.id}`"
              v-model="draft[page.id]"
              class="vs-select sidebar-prefs__select"
            >
              <option v-for="option in placementOptions" :key="option" :value="option">
                {{ t(`ui.sidebar_prefs.placement.${option}`) }}
              </option>
            </select>
          </li>
        </ul>
      </section>
      <section class="sidebar-prefs__group">
        <h3>{{ t('ui.sidebar_prefs.home_heading') }}</h3>
        <label class="sidebar-prefs__check">
          <input v-model="draftPerformance" type="checkbox" />
          <span>
            <strong>{{ t('ui.sidebar_prefs.home_performance') }}</strong>
            <span>{{ t('ui.sidebar_prefs.home_performance_detail') }}</span>
          </span>
        </label>
      </section>
      <p class="sidebar-prefs__note">{{ t('ui.sidebar_prefs.note') }}</p>
    </div>
  </ConfirmDialog>
</template>

<style scoped>
.sidebar-prefs {
  display: grid;
  gap: var(--vs-space-20);
  max-height: min(60vh, 560px);
  overflow-y: auto;
  padding-right: 4px;
}
.sidebar-prefs__presets {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: var(--vs-space-12);
}
.sidebar-prefs__preset {
  display: grid;
  gap: 4px;
  padding: 12px 14px;
  text-align: left;
  color: var(--vs-color-text-primary);
  background: var(--vs-color-bg-raised);
  border: 1px solid var(--vs-color-border-subtle);
  border-radius: var(--vs-radius-card);
  cursor: pointer;
}
.sidebar-prefs__preset span {
  color: var(--vs-color-text-muted);
  font-size: 0.85rem;
}
.sidebar-prefs__preset[aria-pressed='true'] {
  border-color: var(--vs-color-accent-default);
  box-shadow: 0 0 0 1px var(--vs-color-accent-default) inset;
}
.sidebar-prefs__group h3 {
  margin: 0 0 6px;
  font-size: 0.75rem;
  font-weight: 600;
  letter-spacing: 0.06em;
  text-transform: uppercase;
  color: var(--vs-color-text-muted);
}
.sidebar-prefs__group ul {
  display: grid;
  margin: 0;
  padding: 0;
  list-style: none;
}
.sidebar-prefs__row {
  display: grid;
  grid-template-columns: 24px minmax(0, 1fr) auto;
  align-items: center;
  gap: 12px;
  padding: 8px 0;
  border-bottom: 1px solid var(--vs-color-border-subtle);
}
.sidebar-prefs__row:last-child {
  border-bottom: 0;
}
.sidebar-prefs__icon {
  color: var(--vs-color-text-muted);
}
.sidebar-prefs__copy {
  display: grid;
  gap: 2px;
  min-width: 0;
}
.sidebar-prefs__copy label {
  font-weight: 600;
}
.sidebar-prefs__copy span,
.sidebar-prefs__locked,
.sidebar-prefs__note {
  color: var(--vs-color-text-muted);
  font-size: 0.85rem;
}
.sidebar-prefs__select {
  min-width: 150px;
}
.sidebar-prefs__note {
  margin: 0;
}
.sidebar-prefs__check {
  display: flex;
  align-items: flex-start;
  gap: 12px;
  padding: 8px 0;
  cursor: pointer;
}
.sidebar-prefs__check input {
  margin-top: 3px;
  accent-color: var(--vs-color-accent-default);
}
.sidebar-prefs__check > span {
  display: grid;
  gap: 2px;
}
.sidebar-prefs__check > span > span {
  color: var(--vs-color-text-muted);
  font-size: 0.85rem;
}
@media (max-width: 520px) {
  .sidebar-prefs__presets {
    grid-template-columns: 1fr;
  }
  .sidebar-prefs__row {
    grid-template-columns: 24px minmax(0, 1fr);
  }
  .sidebar-prefs__select,
  .sidebar-prefs__locked {
    grid-column: 2;
  }
}
</style>

<style>
/* The shared dialog is sized for short confirmations; this one lists every page. */
.vs-dialog:has(.sidebar-prefs) {
  inline-size: min(calc(100vw - (var(--vs-space-16) * 2)), 640px);
}
</style>
