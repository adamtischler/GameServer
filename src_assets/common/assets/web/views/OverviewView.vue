<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref, watch } from 'vue';
import { useI18n } from 'vue-i18n';

import LinuxCaptureStatus from '@/components/settings/LinuxCaptureStatus.vue';
import VirtualDisplayRecovery from '@/components/VirtualDisplayRecovery.vue';
import { ApiError, apiGet } from '@/api/client';
import {
  AppButton,
  EmptyState,
  InlineAlert,
  LoadingSkeleton,
  PageHeader,
  UiIcon,
  type StatusTone,
} from '@/components/ui';
import type { HostInfo, HostStatsSnapshot } from '@/types/host';
import type { SessionStatus } from '@/types/sessions';
import { appCoverUrl, appName, appUuid, fetchApps, type AppRecord } from '@/services/apps';
import { useNavigationStore } from '@/stores/navigation';
import { useSystemStore } from '@/stores/system';
import { asArray, formatBytes, formatRelativeTime } from '@/utils/format';
import { displayRecoverySupported } from '@/utils/displayRecovery';

interface OverviewWarning {
  key: string;
  title: string;
  detail: string;
  to: string;
  action: string;
}

interface HomeDevice {
  uuid: string;
  name: string;
  connected: boolean;
  /** Milliseconds since the epoch, or null when the device never connected. */
  lastSeen: number | null;
}

interface VigemHealth {
  status?: unknown;
  installed?: unknown;
  required?: unknown;
  version?: unknown;
}

const { locale, t } = useI18n();
const system = useSystemStore();
const nav = useNavigationStore();
const session = ref<SessionStatus | null>(null);
const apps = ref<AppRecord[] | null>(null);
const devices = ref<HomeDevice[] | null>(null);
const failedCovers = ref(new Set<string>());
const SETUP_DISMISSED_KEY = 'vibepollo.home.setup-dismissed';
const STREAMED_KEY = 'vibepollo.home.streamed';
const setupDismissed = ref(localStorage.getItem(SETUP_DISMISSED_KEY) === 'true');
const hasStreamed = ref(localStorage.getItem(STREAMED_KEY) === 'true');
let appsFetchedAt = 0;
const hostStats = ref<HostStatsSnapshot | null>(null);
const statsStale = ref(false);
const hostInfo = ref<HostInfo | null>(null);
const hostPlatform = ref('');
const vigemInstalled = ref<boolean | null>(null);
const vigemRequired = ref<boolean | null>(null);
const vigemVersion = ref('');
const controllerEnabled = ref<boolean | null>(null);
const loading = ref(true);
const refreshing = ref(false);
const fetchErrors = ref<string[]>([]);
const lastUpdatedAt = ref<number | null>(null);
let pollTimer: number | undefined;

function errorMessage(cause: unknown, fallback: string): string {
  return cause instanceof ApiError ? fallback : cause instanceof Error ? cause.message : fallback;
}

function isWindowsPlatform(value: unknown): boolean {
  const platform = String(value ?? '')
    .trim()
    .toLocaleLowerCase();
  return platform === 'windows' || platform.startsWith('win');
}

function enabledValue(value: unknown): boolean {
  if (typeof value === 'boolean') return value;
  if (typeof value === 'number') return value !== 0;
  if (typeof value === 'string') {
    const normalized = value.trim().toLocaleLowerCase();
    return ['1', 'true', 'yes', 'on', 'enabled'].includes(normalized);
  }
  return false;
}

async function refreshVigem(platform: string): Promise<void> {
  // ViGEm is Windows-only. Do not request its endpoint on another host.
  if (!isWindowsPlatform(platform)) {
    controllerEnabled.value = null;
    vigemInstalled.value = null;
    vigemRequired.value = null;
    vigemVersion.value = '';
    return;
  }

  try {
    const config = await apiGet<Record<string, unknown>>('/api/config');
    if (config.status === false) throw new Error('vigem-config-rejected');
    const enabled = enabledValue(config.controller);
    controllerEnabled.value = enabled;
    if (!enabled) {
      vigemInstalled.value = null;
      vigemRequired.value = null;
      vigemVersion.value = '';
      return;
    }

    const health = await apiGet<VigemHealth>('/api/health/vigem');
    // Only a successful, explicit boolean false means the driver is absent.
    // Auth, network, malformed, and unknown responses remain unknown.
    if (health && health.status !== false && typeof health.installed === 'boolean') {
      vigemInstalled.value = health.installed;
      vigemRequired.value = typeof health.required === 'boolean' ? health.required : null;
      vigemVersion.value = typeof health.version === 'string' ? health.version : '';
    } else {
      vigemInstalled.value = null;
      vigemRequired.value = null;
      vigemVersion.value = '';
    }
  } catch {
    controllerEnabled.value = null;
    vigemInstalled.value = null;
    vigemRequired.value = null;
    vigemVersion.value = '';
  }
}

function toHomeDevice(raw: Record<string, unknown>): HomeDevice {
  const seen = Number(raw.last_seen);
  return {
    uuid: typeof raw.uuid === 'string' ? raw.uuid : '',
    name: typeof raw.name === 'string' ? raw.name.trim() : '',
    connected: raw.connected === true || raw.connected === 'true',
    lastSeen:
      raw.last_seen === null || raw.last_seen === undefined || !Number.isFinite(seen) || seen <= 0
        ? null
        : seen < 1_000_000_000_000
          ? seen * 1000
          : seen,
  };
}

// Library and devices for Home. Failures keep the last good data and never block the status hero.
async function refreshHomeData(force: boolean): Promise<void> {
  const tasks: Promise<void>[] = [
    apiGet<unknown>('/api/clients/list')
      .then((payload) => {
        devices.value = asArray<Record<string, unknown>>(payload, 'named_certs')
          .map(toHomeDevice)
          .filter((device) => device.uuid);
      })
      .catch(() => undefined),
  ];
  if (force || apps.value === null || Date.now() - appsFetchedAt > 60_000) {
    tasks.push(
      fetchApps()
        .then((list) => {
          apps.value = list;
          appsFetchedAt = Date.now();
        })
        .catch(() => undefined),
    );
  }
  await Promise.all(tasks);
}

async function refresh(silent = false): Promise<void> {
  if (refreshing.value) return;
  refreshing.value = true;
  if (!silent) loading.value = true;

  void system.refreshHost();
  void refreshHomeData(!silent);
  const results = await Promise.allSettled([
    apiGet<SessionStatus>('/api/session/status'),
    apiGet<HostStatsSnapshot>('/api/host/stats'),
    apiGet<HostInfo>('/api/host/info'),
  ]);

  const nextErrors: string[] = [];
  const [sessionResult, statsResult, infoResult] = results;

  if (sessionResult.status === 'fulfilled') {
    session.value = sessionResult.value;
  } else {
    nextErrors.push(errorMessage(sessionResult.reason, t('ui.overview.errors.streamStatus')));
  }

  if (statsResult.status === 'fulfilled') {
    hostStats.value = statsResult.value;
    statsStale.value = false;
  } else {
    statsStale.value = true;
    nextErrors.push(errorMessage(statsResult.reason, t('ui.overview.errors.hostMetrics')));
  }

  if (infoResult.status === 'fulfilled') {
    hostInfo.value = infoResult.value;
  } else {
    nextErrors.push(errorMessage(infoResult.reason, t('ui.overview.errors.hostInfo')));
  }

  // The system store discovers metadata independently; a display-driver wait
  // must not hold the dashboard's session status and metrics in loading state.
  hostPlatform.value = system.metadata?.platform ?? hostPlatform.value;
  await refreshVigem(hostPlatform.value || system.metadata?.platform || '');

  fetchErrors.value = [...new Set(nextErrors)];
  lastUpdatedAt.value = Date.now();
  refreshing.value = false;
  loading.value = false;
}

const isStreaming = computed(() =>
  Boolean(session.value?.appRunning || (session.value?.activeSessions ?? 0) > 0),
);

const warnings = computed<OverviewWarning[]>(() => {
  const result: OverviewWarning[] = [];
  if (fetchErrors.value.length) {
    result.push({
      key: 'partial-data',
      title: t('ui.overview.warnings.partialData.title'),
      detail: fetchErrors.value[0],
      to: '/logs',
      action: t('ui.overview.actions.openLogs'),
    });
  }
  if (session.value?.paused) {
    result.push({
      key: 'paused-app',
      title: t('ui.overview.warnings.paused.title'),
      detail: t('ui.overview.warnings.paused.detail', {
        app: session.value.appName || t('ui.overview.currentApplication'),
      }),
      to: '/stats',
      action: t('ui.overview.actions.openStats'),
    });
  }
  if (
    session.value?.lastEncoderProbeFailed ||
    system.metadata?.encoder_status?.state === 'failed'
  ) {
    result.push({
      key: 'encoder-probe-failed',
      title: t('ui.overview.warnings.encoderProbe.title'),
      detail: t('ui.overview.warnings.encoderProbe.detail'),
      to: '/logs',
      action: t('ui.overview.actions.openLogs'),
    });
  }
  const hottest = Math.max(hostStats.value?.cpu_percent ?? 0, hostStats.value?.gpu_percent ?? 0);
  if (hottest >= 95) {
    result.push({
      key: 'host-load',
      title: t('ui.overview.warnings.hostLoad.title'),
      detail: t('ui.overview.warnings.hostLoad.detail', { threshold: 95 }),
      to: '/stats',
      action: t('ui.overview.actions.openStats'),
    });
  }
  return result;
});

const showVigemBanner = computed(
  () =>
    isWindowsPlatform(hostPlatform.value || system.metadata?.platform) &&
    controllerEnabled.value === true &&
    vigemInstalled.value === false &&
    vigemRequired.value !== false,
);

const readiness = computed<{ label: string; detail: string; tone: StatusTone }>(() => {
  if (isStreaming.value) {
    return {
      label: t('ui.overview.readiness.streaming'),
      detail: session.value?.appName || t('ui.overview.readiness.remoteSessionActive'),
      tone: 'info',
    };
  }
  if (system.health === 'unknown')
    return {
      label: t('ui.settings.linux.states.unknown'),
      detail: t('ui.settings.linux.unverified'),
      tone: 'neutral',
    };
  if (system.health === 'warning' && !warnings.value.length)
    return {
      label: t('ui.status.needs_attention'),
      detail: t('ui.settings.linux.check_setup'),
      tone: 'warning',
    };
  if (warnings.value.length) {
    return {
      label: t('ui.overview.readiness.attention'),
      detail: warnings.value[0].title,
      tone: 'warning',
    };
  }
  return {
    label: t('ui.overview.readiness.ready'),
    detail: t('ui.overview.readiness.readyDetail'),
    tone: 'success',
  };
});

const lastUpdatedLabel = computed(() =>
  lastUpdatedAt.value
    ? new Intl.DateTimeFormat(locale.value || undefined, {
        hour: 'numeric',
        minute: '2-digit',
      }).format(lastUpdatedAt.value)
    : t('ui.overview.notUpdated'),
);

const readinessIcon = computed(() => {
  if (readiness.value.tone === 'warning') return 'alert-triangle';
  if (readiness.value.tone === 'neutral') return 'info';
  return isStreaming.value ? 'activity' : 'check-circle';
});
const primaryAction = computed(() => {
  if (isStreaming.value)
    return { to: '/stats', label: t('ui.overview.actions.openStats'), icon: 'activity' } as const;
  if (warnings.value.length)
    return {
      to: warnings.value[0].to,
      label: warnings.value[0].action,
      icon: 'chevron-right',
    } as const;
  if (system.health === 'unknown' || system.health === 'warning')
    return {
      to: '/settings?category=display',
      label: t('ui.overview.actions.reviewSetup'),
      icon: 'settings',
    } as const;
  return { to: '/pair', label: t('ui.overview.actions.pairDevice'), icon: 'plus' } as const;
});
function isRemoteSessionApp(app: AppRecord): boolean {
  return app['remote-session'] === 'input' || app['remote-session'] === 'monitor';
}
const games = computed(() =>
  (apps.value ?? []).filter(
    (app) => !isRemoteSessionApp(app) && appName(app).toLocaleLowerCase() !== 'desktop',
  ),
);
const shownApps = computed(() => (apps.value ?? []).filter((app) => appUuid(app)).slice(0, 8));
function appInitials(app: AppRecord): string {
  const words = appName(app).split(/\s+/).filter(Boolean);
  return (
    words.length > 1 ? words[0][0] + words[1][0] : appName(app).slice(0, 2)
  ).toLocaleUpperCase();
}
function coverFailed(app: AppRecord): void {
  failedCovers.value = new Set(failedCovers.value).add(appUuid(app));
}

const sortedDevices = computed(() =>
  [...(devices.value ?? [])].sort(
    (left, right) =>
      Number(right.connected) - Number(left.connected) ||
      (right.lastSeen ?? 0) - (left.lastSeen ?? 0),
  ),
);
function deviceStatus(device: HomeDevice): string {
  if (device.connected) return t('ui.devices.last_seen.active_now');
  if (device.lastSeen === null) return t('ui.devices.last_seen.never');
  return formatRelativeTime(device.lastSeen, locale.value, t('_common.unknown'));
}

// "Get set up" checklist: shown until every step is done or the user hides it.
const setupSteps = computed(
  () =>
    [
      { key: 'pair', icon: 'devices', to: '/pair', done: (devices.value?.length ?? 0) > 0 },
      { key: 'games', icon: 'library', to: '/library', done: games.value.length > 0 },
      {
        key: 'stream',
        icon: 'play',
        to: '/stream',
        done:
          hasStreamed.value ||
          (devices.value ?? []).some((device) => device.connected || device.lastSeen !== null),
      },
    ] as const,
);
const setupDone = computed(() => setupSteps.value.filter((step) => step.done).length);
const showSetup = computed(
  () =>
    !setupDismissed.value &&
    devices.value !== null &&
    apps.value !== null &&
    setupDone.value < setupSteps.value.length,
);
function dismissSetup(): void {
  setupDismissed.value = true;
  localStorage.setItem(SETUP_DISMISSED_KEY, 'true');
}
watch(
  () => isStreaming.value,
  (streaming) => {
    if (streaming && !hasStreamed.value) {
      hasStreamed.value = true;
      localStorage.setItem(STREAMED_KEY, 'true');
    }
  },
  { immediate: true },
);
const recoverySupported = computed(() =>
  displayRecoverySupported(hostPlatform.value || system.metadata?.platform || ''),
);
const metrics = computed(() => [
  { label: t('host.cpu'), value: hostStats.value?.cpu_percent },
  { label: t('host.gpu'), value: hostStats.value?.gpu_percent },
  { label: t('ui.overview.memory'), value: hostStats.value?.ram_percent },
  { label: t('host.vram'), value: hostStats.value?.vram_percent },
]);
function validPercent(value: number | undefined): value is number {
  return typeof value === 'number' && Number.isFinite(value) && value >= 0 && value <= 100;
}
function percent(value: number | undefined): string {
  return validPercent(value)
    ? new Intl.NumberFormat(locale.value || undefined, {
        maximumFractionDigits: 0,
        style: 'percent',
      }).format((value ?? 0) / 100)
    : t('ui.overview.unavailable');
}

function onVisibilityChange(): void {
  if (document.visibilityState === 'visible') void refresh(true);
}

onMounted(() => {
  void refresh();
  pollTimer = window.setInterval(() => {
    if (document.visibilityState === 'visible') void refresh(true);
  }, 10_000);
  document.addEventListener('visibilitychange', onVisibilityChange);
});

onBeforeUnmount(() => {
  if (pollTimer) window.clearInterval(pollTimer);
  document.removeEventListener('visibilitychange', onVisibilityChange);
});
</script>

<template>
  <div class="page page--wide overview-page">
    <PageHeader :title="t('ui.overview.title')" :description="t('ui.overview.description')">
      <template #actions>
        <div class="overview-refresh">
          <span class="overview-updated">{{
            t('ui.overview.updated', { time: lastUpdatedLabel })
          }}</span>
          <AppButton
            icon="refresh"
            :label="t('_common.refresh')"
            variant="secondary"
            :busy="refreshing"
            :busy-label="t('ui.overview.refreshing')"
            @click="refresh(true)"
          />
        </div>
      </template>
    </PageHeader>
    <div class="visually-hidden" aria-live="polite" aria-atomic="true">{{ readiness.label }}</div>
    <template v-if="loading">
      <LoadingSkeleton variant="block" height="184px" :label="t('ui.overview.loadingReadiness')" />
      <LoadingSkeleton variant="block" height="320px" :label="t('ui.overview.loadingReadiness')" />
    </template>
    <template v-else>
      <section
        class="readiness-panel"
        :data-tone="readiness.tone"
        aria-labelledby="readiness-title"
      >
        <div class="readiness-panel__state">
          <span class="readiness-panel__icon" aria-hidden="true"
            ><UiIcon :name="readinessIcon" :size="28"
          /></span>
          <div class="readiness-panel__copy">
            <span class="readiness-panel__eyebrow">{{
              t('ui.overview.readiness.hostStatus')
            }}</span>
            <h2 id="readiness-title">{{ readiness.label }}</h2>
            <p>{{ readiness.detail }}</p>
            <p v-if="isStreaming" class="readiness-panel__sessions">
              {{
                t(
                  (session?.activeSessions ?? 0) === 1
                    ? 'ui.overview.activeSessions.one'
                    : 'ui.overview.activeSessions.other',
                  { count: session?.activeSessions ?? 0 },
                )
              }}
            </p>
          </div>
        </div>
        <div class="readiness-panel__actions">
          <RouterLink class="button button--primary" :to="primaryAction.to">
            <UiIcon :name="primaryAction.icon" />{{ primaryAction.label }}
          </RouterLink>
          <RouterLink v-if="!isStreaming" class="button button--secondary" to="/stream">
            <UiIcon name="play" />{{ t('ui.overview.actions.startBrowserStream') }}
          </RouterLink>
        </div>
      </section>

      <div v-if="showVigemBanner || warnings.length" class="overview-notices">
        <InlineAlert v-if="showVigemBanner" tone="warning" :title="t('config.vigem_missing_title')">
          {{ t('config.vigem_missing_desc') }}
          <span v-if="vigemVersion" class="overview-vigem-version">
            ({{ t('config.vigem_detected_version') }}: {{ vigemVersion }})
          </span>
          <template #actions>
            <a
              href="https://github.com/nefarius/ViGEmBus/releases/latest"
              target="_blank"
              rel="noopener noreferrer"
            >
              {{ t('config.vigem_install') }}
              <UiIcon name="external-link" :size="14" aria-hidden="true" />
            </a>
          </template>
        </InlineAlert>
        <InlineAlert
          v-for="warning in warnings"
          :key="warning.key"
          tone="warning"
          :title="warning.title"
        >
          {{ warning.detail }}
          <template #actions
            ><RouterLink :to="warning.to">{{ warning.action }}</RouterLink></template
          >
        </InlineAlert>
      </div>
      <InlineAlert
        v-if="fetchErrors.length > 1"
        tone="warning"
        :title="t('ui.overview.additionalDataUnavailable')"
      >
        {{ fetchErrors.slice(1).join(' ') }}
      </InlineAlert>

      <section v-if="showSetup" class="overview-panel setup-panel" aria-labelledby="setup-title">
        <div class="overview-panel__heading">
          <div>
            <h2 id="setup-title">{{ t('ui.home.setup.title') }}</h2>
            <p>{{ t('ui.home.setup.progress', { done: setupDone, total: setupSteps.length }) }}</p>
          </div>
          <button type="button" class="overview-text-button" @click="dismissSetup">
            {{ t('ui.home.setup.dismiss') }}
          </button>
        </div>
        <div class="setup-progress" aria-hidden="true">
          <span :style="{ width: `${(setupDone / setupSteps.length) * 100}%` }" />
        </div>
        <ol class="setup-steps">
          <li v-for="step in setupSteps" :key="step.key">
            <RouterLink class="setup-step" :class="{ 'setup-step--done': step.done }" :to="step.to">
              <span class="setup-step__icon" aria-hidden="true">
                <UiIcon :name="step.done ? 'check' : step.icon" :size="18" />
              </span>
              <span class="setup-step__copy">
                <strong>{{ t(`ui.home.setup.${step.key}.title`) }}</strong>
                <span>{{ t(`ui.home.setup.${step.key}.detail`) }}</span>
              </span>
              <span v-if="step.done" class="setup-step__done">{{ t('ui.home.setup.done') }}</span>
              <UiIcon v-else name="chevron-right" :size="16" />
            </RouterLink>
          </li>
        </ol>
      </section>

      <section v-if="apps" class="overview-panel" aria-labelledby="home-library-title">
        <div class="overview-panel__heading">
          <h2 id="home-library-title">{{ t('ui.home.library.title') }}</h2>
          <RouterLink class="overview-detail-link" to="/library"
            >{{ t('ui.home.library.see_all', { count: apps.length }) }}<UiIcon name="chevron-right"
          /></RouterLink>
        </div>
        <ul v-if="shownApps.length" class="home-games">
          <li v-for="app in shownApps" :key="appUuid(app)">
            <RouterLink
              class="home-game"
              :to="{ name: 'application', params: { id: appUuid(app) } }"
            >
              <span class="home-game__art">
                <img
                  v-if="!failedCovers.has(appUuid(app))"
                  :src="appCoverUrl(app)"
                  alt=""
                  loading="lazy"
                  @error="coverFailed(app)"
                />
                <span v-else class="home-game__fallback" aria-hidden="true">{{
                  appInitials(app)
                }}</span>
              </span>
              <span class="home-game__name">{{ appName(app) || t('_common.unknown') }}</span>
            </RouterLink>
          </li>
        </ul>
        <EmptyState
          v-else
          compact
          icon="library"
          :title="t('ui.home.library.empty_title')"
          :description="t('ui.home.library.empty_detail')"
        >
          <RouterLink class="button button--secondary" to="/library/new">
            <UiIcon name="plus" />{{ t('ui.overview.actions.addApplication') }}
          </RouterLink>
        </EmptyState>
      </section>

      <div class="overview-detail-grid">
        <section class="overview-panel" aria-labelledby="home-devices-title">
          <div class="overview-panel__heading">
            <h2 id="home-devices-title">{{ t('ui.home.devices.title') }}</h2>
            <RouterLink class="overview-detail-link" to="/devices"
              >{{ t('ui.overview.actions.manage') }}<UiIcon name="chevron-right"
            /></RouterLink>
          </div>
          <ul v-if="sortedDevices.length" class="home-devices">
            <li v-for="device in sortedDevices.slice(0, 5)" :key="device.uuid">
              <span class="home-device__icon" aria-hidden="true"
                ><UiIcon name="devices" :size="18"
              /></span>
              <span class="home-device__name">{{ device.name || t('_common.unknown') }}</span>
              <span class="home-device__status" :data-live="device.connected">{{
                deviceStatus(device)
              }}</span>
            </li>
          </ul>
          <EmptyState
            v-else-if="devices"
            compact
            icon="devices"
            :title="t('ui.home.devices.empty_title')"
            :description="t('ui.home.devices.empty_detail')"
          />
          <RouterLink class="button button--secondary home-devices__pair" to="/pair">
            <UiIcon name="plus" />{{ t('ui.overview.actions.pairDevice') }}
          </RouterLink>
        </section>

        <section class="overview-panel" aria-labelledby="home-help-title">
          <div class="overview-panel__heading">
            <h2 id="home-help-title">{{ t('ui.home.help.title') }}</h2>
          </div>
          <details v-if="recoverySupported" class="home-help__recovery">
            <summary>
              <UiIcon name="alert-triangle" :size="18" />
              <span>
                <strong>{{ t('ui.home.help.screen_stuck') }}</strong>
                <span>{{ t('ui.home.help.screen_stuck_detail') }}</span>
              </span>
              <UiIcon name="chevron-down" :size="16" class="home-help__chevron" />
            </summary>
            <VirtualDisplayRecovery @recovered="refresh(true)" />
          </details>
          <nav class="home-help__links" :aria-label="t('ui.home.help.title')">
            <RouterLink to="/logs"
              ><UiIcon name="logs" :size="16" />{{ t('ui.home.help.logs') }}</RouterLink
            >
            <RouterLink to="/maintenance"
              ><UiIcon name="help" :size="16" />{{ t('ui.home.help.maintenance') }}</RouterLink
            >
            <a
              href="https://github.com/Nonary/Vibepollo/issues/new/choose"
              target="_blank"
              rel="noopener noreferrer"
              ><UiIcon name="external-link" :size="16" />{{ t('ui.overview.actions.reportBug') }}</a
            >
          </nav>
        </section>
      </div>

      <section
        v-if="nav.homePerformance"
        class="overview-panel"
        aria-labelledby="host-metrics-title"
      >
        <div class="overview-panel__heading">
          <div>
            <h2 id="host-metrics-title">{{ t('ui.overview.hostLoad.title') }}</h2>
            <p :class="{ 'overview-stale': statsStale && hostStats }">
              {{
                t(
                  statsStale && hostStats
                    ? 'ui.overview.hostLoad.staleDescription'
                    : 'ui.overview.hostLoad.description',
                )
              }}
            </p>
          </div>
          <RouterLink class="overview-detail-link" to="/stats"
            >{{ t('ui.overview.actions.viewDetails') }}<UiIcon name="chevron-right"
          /></RouterLink>
        </div>
        <dl v-if="hostStats" class="metric-grid">
          <div
            v-for="metric in metrics"
            :key="metric.label"
            :class="{ 'metric--unavailable': !validPercent(metric.value) }"
          >
            <dt>{{ metric.label }}</dt>
            <dd>{{ percent(metric.value) }}</dd>
            <div class="metric-track" aria-hidden="true">
              <span
                :style="{ width: `${validPercent(metric.value) ? metric.value : 0}%` }"
                :data-high="validPercent(metric.value) && metric.value >= 95"
              />
            </div>
          </div>
        </dl>
        <EmptyState
          v-else
          compact
          icon="activity"
          :title="t('ui.overview.hostLoad.unavailableTitle')"
          :description="t('ui.overview.hostLoad.unavailableDescription')"
        />
        <p
          v-if="hostStats && hostStats.ram_total_bytes > 0 && hostStats.ram_used_bytes >= 0"
          class="metric-footnote"
        >
          {{
            t('ui.overview.hostLoad.memoryInUse', {
              total: formatBytes(hostStats.ram_total_bytes, locale),
              used: formatBytes(hostStats.ram_used_bytes, locale),
            })
          }}
        </p>
        <dl class="host-details" :aria-label="t('ui.overview.hostDetails')">
          <div>
            <dt>{{ t('ui.overview.processor') }}</dt>
            <dd>{{ hostInfo?.cpu_model || t('ui.overview.unavailable') }}</dd>
          </div>
          <div>
            <dt>{{ t('ui.overview.graphics') }}</dt>
            <dd>{{ hostInfo?.gpu_model || t('ui.overview.unavailable') }}</dd>
          </div>
        </dl>
      </section>
      <LinuxCaptureStatus
        v-if="system.metadata?.platform === 'linux'"
        :metadata="system.metadata"
        :virtual-mode="
          system.metadata.capture_status?.virtual_display_configured === false
            ? 'disabled'
            : undefined
        "
      />
      <footer class="overview-footer">
        <span
          >{{ t('ui.overview.installedVersion') }}
          <strong>{{ system.metadata?.version || t('_common.unknown') }}</strong></span
        >
        <nav :aria-label="t('ui.overview.support')">
          <button
            type="button"
            class="overview-text-button"
            @click="nav.setHomePerformance(!nav.homePerformance)"
          >
            <UiIcon name="activity" :size="14" />{{
              t(nav.homePerformance ? 'ui.home.performance.hide' : 'ui.home.performance.show')
            }}
          </button>
          <a
            href="https://github.com/Nonary/Vibepollo/releases/latest"
            target="_blank"
            rel="noopener noreferrer"
            >{{ t('ui.overview.actions.checkUpdates') }}<UiIcon name="external-link" :size="14"
          /></a>
        </nav>
      </footer>
    </template>
  </div>
</template>

<style scoped>
.overview-page {
  display: grid;
  gap: var(--vs-space-24);
}
.overview-refresh {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: var(--vs-space-16);
}
.overview-updated {
  color: var(--vs-color-text-muted);
  font-size: var(--vs-type-size-metadata);
}
.readiness-panel,
.overview-panel {
  min-width: 0;
  border: var(--vs-border-width) solid var(--vs-color-border-subtle);
  border-radius: var(--vs-radius-card);
  background: var(--vs-color-bg-surface);
}
.readiness-panel {
  --readiness-color: var(--vs-color-status-success);
  display: flex;
  min-height: 184px;
  align-items: center;
  justify-content: space-between;
  gap: var(--vs-space-32);
  padding: var(--vs-space-32);
}
.readiness-panel[data-tone='info'] {
  --readiness-color: var(--vs-color-status-info);
}
.readiness-panel[data-tone='warning'] {
  --readiness-color: var(--vs-color-status-warning);
}
.readiness-panel[data-tone='neutral'] {
  --readiness-color: var(--vs-color-text-muted);
}
.readiness-panel__state {
  display: flex;
  min-width: 0;
  align-items: center;
  gap: var(--vs-space-20);
}
.readiness-panel__copy {
  min-width: 0;
}
.readiness-panel__eyebrow {
  color: var(--readiness-color);
  font-size: var(--vs-type-size-metadata);
  font-weight: var(--vs-type-weight-medium);
}
.readiness-panel__icon {
  display: grid;
  width: var(--vs-space-64);
  height: var(--vs-space-64);
  flex: none;
  place-items: center;
  border: 1px solid color-mix(in srgb, var(--readiness-color) 22%, transparent);
  border-radius: var(--vs-radius-dialog);
  background: color-mix(in srgb, var(--readiness-color) 8%, transparent);
  color: var(--readiness-color);
}
.readiness-panel h2 {
  margin: var(--vs-space-4) 0 var(--vs-space-8);
  font-size: 28px;
  line-height: 36px;
}
.readiness-panel p {
  max-width: 32rem;
  color: var(--vs-color-text-secondary);
  font-size: var(--vs-type-size-control);
}
.readiness-panel__sessions {
  margin-top: var(--vs-space-8);
}
.readiness-panel__actions {
  display: flex;
  flex: 0 0 auto;
  flex-direction: column;
  gap: var(--vs-space-8);
}
.overview-notices {
  display: grid;
  gap: var(--vs-space-12);
}
.overview-vigem-version {
  color: var(--vs-color-text-muted);
}
.overview-detail-grid {
  display: grid;
  grid-template-columns: minmax(0, 1.25fr) minmax(0, 1fr);
  gap: var(--vs-space-24);
}
.overview-panel {
  padding: var(--vs-space-24);
}
.overview-panel__heading {
  display: flex;
  flex-wrap: wrap;
  align-items: flex-start;
  justify-content: space-between;
  gap: var(--vs-space-12);
}
.overview-panel h2 {
  font-size: 16px;
  line-height: 24px;
}
.overview-panel__heading p {
  margin-top: var(--vs-space-4);
  color: var(--vs-color-text-muted);
  font-size: var(--vs-type-size-metadata);
}
.overview-panel__heading .overview-stale {
  color: var(--vs-color-status-warning);
}
.overview-detail-link {
  display: inline-flex;
  align-items: center;
  gap: var(--vs-space-4);
  font-size: 12px;
  text-decoration: none;
}
.metric-grid {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: var(--vs-space-20);
  margin-top: var(--vs-space-32);
}
.metric-grid > div {
  min-width: 0;
}
.metric-grid dt {
  color: var(--vs-color-text-secondary);
  font-size: var(--vs-type-size-metadata);
}
.metric-grid dd {
  margin: var(--vs-space-8) 0 var(--vs-space-16);
  font-size: 28px;
  line-height: 36px;
  font-weight: var(--vs-type-weight-medium);
  letter-spacing: -0.04em;
  font-variant-numeric: tabular-nums;
}
.metric-grid .metric--unavailable dd {
  font-size: var(--vs-type-size-helper);
  letter-spacing: normal;
}
.metric-track {
  height: 4px;
  overflow: hidden;
  border-radius: var(--vs-radius-pill);
  background: var(--vs-color-border-subtle);
}
.metric-track > span {
  display: block;
  height: 100%;
  background: var(--vs-color-accent-default);
  border-radius: inherit;
}
.metric-track > span[data-high='true'] {
  background: var(--vs-color-status-warning);
}
.metric-footnote {
  margin-top: var(--vs-space-16);
  color: var(--vs-color-text-muted);
  font-size: var(--vs-type-size-helper);
}
.host-details {
  display: grid;
  gap: var(--vs-space-12);
  padding-top: var(--vs-space-20);
  margin-top: var(--vs-space-24);
  border-top: 1px solid var(--vs-color-border-subtle);
  font-size: var(--vs-type-size-metadata);
}
.host-details > div {
  display: flex;
  flex-wrap: wrap;
  justify-content: space-between;
  gap: var(--vs-space-8) var(--vs-space-16);
}
.host-details dt {
  color: var(--vs-color-text-muted);
}
.host-details dd {
  color: var(--vs-color-text-secondary);
  overflow-wrap: anywhere;
}
.overview-text-button {
  display: inline-flex;
  align-items: center;
  gap: var(--vs-space-8);
  padding: 0;
  border: 0;
  background: none;
  color: var(--vs-color-text-muted);
  font: inherit;
  font-size: var(--vs-type-size-helper);
  cursor: pointer;
}
.overview-text-button:hover {
  color: var(--vs-color-accent-default);
}
.setup-progress {
  height: 4px;
  margin-top: var(--vs-space-16);
  overflow: hidden;
  border-radius: var(--vs-radius-pill);
  background: var(--vs-color-border-subtle);
}
.setup-progress > span {
  display: block;
  height: 100%;
  border-radius: inherit;
  background: var(--vs-color-status-success);
  transition: width var(--vs-motion-duration-overlay);
}
.setup-steps {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(min(100%, 260px), 1fr));
  gap: var(--vs-space-12);
  margin: var(--vs-space-20) 0 0;
  padding: 0;
  list-style: none;
}
.setup-step {
  display: flex;
  height: 100%;
  align-items: center;
  gap: var(--vs-space-12);
  padding: var(--vs-space-16);
  border: 1px solid var(--vs-color-border-subtle);
  border-radius: var(--vs-radius-control);
  color: var(--vs-color-text-muted);
  text-decoration: none;
}
.setup-step:hover {
  border-color: var(--vs-color-accent-default);
}
.setup-step__icon {
  display: grid;
  flex: none;
  width: 36px;
  height: 36px;
  place-items: center;
  border-radius: 50%;
  background: var(--vs-color-bg-subtle);
  color: var(--vs-color-text-secondary);
}
.setup-step--done .setup-step__icon {
  background: color-mix(in srgb, var(--vs-color-status-success) 16%, transparent);
  color: var(--vs-color-status-success);
}
.setup-step__copy {
  display: grid;
  min-width: 0;
  flex: 1;
  gap: 2px;
  font-size: var(--vs-type-size-metadata);
}
.setup-step__copy strong {
  color: var(--vs-color-text-primary);
  font-size: var(--vs-type-size-control);
  font-weight: var(--vs-type-weight-medium);
}
.setup-step--done .setup-step__copy strong {
  color: var(--vs-color-text-secondary);
}
.setup-step__done {
  color: var(--vs-color-status-success);
  font-size: var(--vs-type-size-helper);
}
.home-games {
  display: grid;
  grid-template-columns: repeat(auto-fill, minmax(128px, 1fr));
  gap: var(--vs-space-16);
  margin: var(--vs-space-20) 0 0;
  padding: 0;
  list-style: none;
}
.home-game {
  display: grid;
  gap: var(--vs-space-8);
  color: var(--vs-color-text-secondary);
  text-decoration: none;
}
.home-game__art {
  display: grid;
  aspect-ratio: 3 / 4;
  overflow: hidden;
  place-items: center;
  border: 1px solid var(--vs-color-border-subtle);
  border-radius: var(--vs-game-card-radius, var(--vs-radius-card));
  background: var(--vs-color-bg-subtle);
  transition:
    transform var(--vs-motion-duration-control),
    border-color var(--vs-motion-duration-control);
}
.home-game__art img {
  width: 100%;
  height: 100%;
  object-fit: cover;
}
.home-game__fallback {
  color: var(--vs-color-text-muted);
  font-size: 28px;
  font-weight: var(--vs-type-weight-medium);
}
.home-game:hover .home-game__art {
  transform: translateY(-2px);
  border-color: var(--vs-color-accent-default);
}
.home-game:hover .home-game__name {
  color: var(--vs-color-text-primary);
}
.home-game__name {
  overflow: hidden;
  font-size: var(--vs-type-size-metadata);
  text-overflow: ellipsis;
  white-space: nowrap;
}
.home-devices {
  display: grid;
  margin: var(--vs-space-12) 0 var(--vs-space-16);
  padding: 0;
  list-style: none;
}
.home-devices li {
  display: flex;
  align-items: center;
  gap: var(--vs-space-12);
  padding: var(--vs-space-12) 0;
  font-size: var(--vs-type-size-control);
}
.home-devices li + li {
  border-top: 1px solid var(--vs-color-border-subtle);
}
.home-device__icon {
  display: grid;
  flex: none;
  width: 36px;
  height: 36px;
  place-items: center;
  border-radius: var(--vs-radius-control);
  background: var(--vs-color-bg-subtle);
  color: var(--vs-color-text-secondary);
}
.home-device__name {
  min-width: 0;
  flex: 1;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}
.home-device__status {
  flex: none;
  color: var(--vs-color-text-muted);
  font-size: var(--vs-type-size-metadata);
}
.home-device__status[data-live='true'] {
  color: var(--vs-color-status-success);
}
.home-devices__pair {
  margin-top: var(--vs-space-16);
}
.home-help__recovery {
  margin-top: var(--vs-space-16);
  border: 1px solid var(--vs-color-border-subtle);
  border-radius: var(--vs-radius-control);
}
.home-help__recovery summary {
  display: flex;
  align-items: center;
  gap: var(--vs-space-12);
  padding: var(--vs-space-12) var(--vs-space-16);
  color: var(--vs-color-status-warning);
  cursor: pointer;
  list-style: none;
}
.home-help__recovery summary::-webkit-details-marker {
  display: none;
}
.home-help__recovery summary > span {
  display: grid;
  min-width: 0;
  flex: 1;
  gap: 2px;
  color: var(--vs-color-text-muted);
  font-size: var(--vs-type-size-metadata);
}
.home-help__recovery summary strong {
  color: var(--vs-color-text-primary);
  font-size: var(--vs-type-size-control);
  font-weight: var(--vs-type-weight-medium);
}
.home-help__chevron {
  color: var(--vs-color-text-muted);
  transition: transform var(--vs-motion-duration-control);
}
.home-help__recovery[open] .home-help__chevron {
  transform: rotate(180deg);
}
.home-help__recovery :deep(.display-recovery) {
  border: 0;
  border-top: 1px solid var(--vs-color-border-subtle);
  border-radius: 0;
  background: none;
}
.home-help__links {
  display: grid;
  gap: var(--vs-space-4);
  margin-top: var(--vs-space-12);
}
.home-help__links a {
  display: flex;
  align-items: center;
  gap: var(--vs-space-12);
  padding: var(--vs-space-8) 0;
  color: var(--vs-color-text-secondary);
  font-size: var(--vs-type-size-control);
  text-decoration: none;
}
.home-help__links a:hover {
  color: var(--vs-color-accent-default);
}
.overview-page :deep(.linux-capture) {
  margin-bottom: 0;
}
.overview-footer {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: space-between;
  gap: var(--vs-space-16);
  color: var(--vs-color-text-muted);
  font-size: var(--vs-type-size-helper);
}
.overview-footer strong {
  margin-left: var(--vs-space-8);
  font-weight: var(--vs-type-weight-medium);
  color: var(--vs-color-text-secondary);
}
.overview-footer nav {
  display: flex;
  flex-wrap: wrap;
  gap: var(--vs-space-24);
}
.overview-footer a {
  display: inline-flex;
  align-items: center;
  gap: var(--vs-space-8);
  color: var(--vs-color-text-muted);
  text-decoration: none;
}
.overview-footer a:hover {
  color: var(--vs-color-accent-default);
}
@media (max-width: 1199px) {
  .overview-detail-grid {
    grid-template-columns: minmax(0, 1fr);
  }
}
@media (max-width: 767px) {
  .readiness-panel {
    padding: var(--vs-space-24);
    align-items: stretch;
    flex-direction: column;
    gap: var(--vs-space-24);
  }
  .readiness-panel__state {
    align-items: flex-start;
  }
  .readiness-panel__icon {
    width: 44px;
    height: 44px;
  }
  .readiness-panel h2 {
    font-size: 24px;
    line-height: 32px;
  }
  .overview-panel {
    padding: var(--vs-space-20);
  }
  .metric-grid {
    grid-template-columns: repeat(2, minmax(0, 1fr));
    gap: var(--vs-space-24);
  }
  .home-games {
    grid-template-columns: repeat(3, minmax(0, 1fr));
    gap: var(--vs-space-12);
  }
}
@media (max-width: 359px) {
  .readiness-panel__state {
    flex-direction: column;
  }
}
@media (forced-colors: active) {
  .readiness-panel__icon,
  .metric-track {
    border: 1px solid CanvasText;
  }
  .metric-track > span {
    background: Highlight;
    forced-color-adjust: none;
  }
}
</style>
