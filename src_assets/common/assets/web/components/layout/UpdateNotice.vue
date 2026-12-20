<script setup lang="ts">
import { onBeforeUnmount, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';
import { apiGet } from '@/api/client';
import { AppButton, InlineAlert } from '@/components/ui';
import { useNavigationStore } from '@/stores/navigation';
import { useSystemStore } from '@/stores/system';
import type { ChangelogEntry } from '@/utils/changelog';
import {
  selectAvailableUpdate,
  fetchUpdateReleases,
  dismissedUpdate,
  dismissUpdate,
  prereleasesEnabled,
} from '@/utils/updates';

const system = useSystemStore();
const navigation = useNavigationStore();
const { t } = useI18n();
const available = ref<ChangelogEntry | null>(null);
const loading = ref(false);
let timer: ReturnType<typeof setTimeout> | undefined;
let stopped = false;
let controller: AbortController | undefined;

async function check(forced = false): Promise<void> {
  // A failed check stays silent here: the Maintenance page has its own release check and error.
  if (loading.value || !system.metadata?.version || stopped || !navigation.updateNotices) return;
  clearTimeout(timer);
  loading.value = true;
  let nextCheck = 300000;
  controller = new AbortController();
  const timeout = setTimeout(() => controller?.abort(), 15000);
  try {
    const config = await apiGet<Record<string, unknown>>('/api/config', {
      signal: controller.signal,
    });
    const interval = Number(config.update_check_interval ?? 86400);
    nextCheck = Number.isFinite(interval) && interval >= 0 ? interval * 1000 : 86400000;
    if (nextCheck === 0 && !forced) return;
    const releases = await fetchUpdateReleases(
      controller.signal,
      system.metadata.platform,
      prereleasesEnabled(config.notify_pre_releases),
      system.metadata.architecture ?? 'unknown',
    );
    const selected = selectAvailableUpdate(
      system.metadata.version,
      releases,
      config.notify_pre_releases,
      system.metadata.platform,
      system.metadata.architecture ?? 'unknown',
    );
    available.value = selected && !dismissedUpdate(localStorage, selected.tag) ? selected : null;
  } catch {
    available.value = null;
  } finally {
    clearTimeout(timeout);
    loading.value = false;
    if (!stopped && nextCheck > 0 && navigation.updateNotices)
      timer = setTimeout(() => void check(), Math.min(2147483647, Math.max(60000, nextCheck)));
  }
}

watch(
  () => [system.metadata?.version, navigation.updateNotices] as const,
  ([, enabled]) => {
    if (enabled) void check();
    else {
      clearTimeout(timer);
      available.value = null;
    }
  },
  { immediate: true },
);
onBeforeUnmount(() => {
  stopped = true;
  clearTimeout(timer);
  controller?.abort();
});
function dismiss(): void {
  if (available.value) dismissUpdate(localStorage, available.value.tag);
  available.value = null;
}
function stopNotices(): void {
  navigation.setUpdateNotices(false);
}
</script>

<template>
  <div v-if="available" class="update-notice">
    <InlineAlert
      v-if="available"
      tone="info"
      announce="polite"
      :title="t('ui.updates.available', { version: available.tag })"
    >
      <a
        :href="
          available.url?.startsWith('https://github.com/Nonary/Vibepollo/releases/')
            ? available.url
            : 'https://github.com/Nonary/Vibepollo/releases'
        "
        target="_blank"
        rel="noopener noreferrer"
        >{{ t('ui.maintenance.releases.open') }}</a
      >
      <AppButton label="Dismiss this update" variant="secondary" @click="dismiss" />
      <AppButton :label="t('ui.updates.stop_notices')" variant="tertiary" @click="stopNotices" />
    </InlineAlert>
  </div>
</template>

<style scoped>
.update-notice {
  display: grid;
  gap: var(--vs-space-12);
  margin: var(--vs-space-24);
}
</style>
