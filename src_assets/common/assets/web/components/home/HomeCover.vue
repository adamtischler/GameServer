<script setup lang="ts">
import { onBeforeUnmount, onMounted, ref } from 'vue';

import { homeCover } from '@/services/home';

const props = defineProps<{ name: string; uuid?: string; url?: string }>();

const root = ref<HTMLElement | null>(null);
const source = ref('');
let observer: IntersectionObserver | undefined;
let disposed = false;

async function load(): Promise<void> {
  observer?.disconnect();
  if (props.url) {
    source.value = props.url;
    return;
  }
  if (!props.uuid) return;
  try {
    const loaded = await homeCover(props.uuid);
    if (disposed) URL.revokeObjectURL(loaded);
    else source.value = loaded;
  } catch {
    // The game's name stands in for a missing cover.
  }
}

onMounted(() => {
  observer = new IntersectionObserver(
    (entries) => {
      if (entries.some((entry) => entry.isIntersecting)) void load();
    },
    { rootMargin: '400px' },
  );
  if (root.value) observer.observe(root.value);
});

onBeforeUnmount(() => {
  disposed = true;
  observer?.disconnect();
  if (source.value.startsWith('blob:')) URL.revokeObjectURL(source.value);
});
</script>

<template>
  <span ref="root" class="home-cover">
    <img v-if="source" :src="source" alt="" @error="source = ''" />
    <span v-else class="home-cover__name" aria-hidden="true">{{ name }}</span>
  </span>
</template>

<style scoped>
.home-cover {
  display: grid;
  overflow: hidden;
  aspect-ratio: 2 / 3;
  place-items: center;
  border-radius: 12px;
  background: linear-gradient(160deg, var(--vs-color-bg-raised), var(--vs-color-bg-surface));
}

.home-cover img {
  width: 100%;
  height: 100%;
  object-fit: cover;
}

.home-cover__name {
  padding: 12px;
  color: var(--vs-color-text-primary);
  font-size: 1.15em;
  font-weight: 600;
  text-align: center;
  overflow-wrap: anywhere;
}
</style>
