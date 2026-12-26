<!-- Copyright (c) 2026 liucl
     slic3rw is licensed under Mulan PSL v2.
     You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
     See the LICENSE file in src/slic3rw for the full text. -->
<script setup lang="ts">
// The view bar in the corner of the canvas: the six axis views, the three-quarter one and the grid
// toggle, each an icon with the view's name as its tooltip. The wx canvas puts the same set behind a
// right-click menu and the 1–6 / 0 keys; here they are both a menu away and one click away.

import { VIEW_NAMES } from '../lib/view'
import type { ViewName } from '../lib/view'
import { useI18n } from '../composables/i18n'

defineProps<{ grid: boolean }>()

const emit = defineEmits<{
  (e: 'view', name: ViewName): void
  (e: 'grid', on: boolean): void
}>()

const { t } = useI18n()

/** 16-unit icons drawn with strokes so they take the button's colour: a plate seen from the named
 *  side, with the camera arrow on that side. */
const icons: Record<ViewName, string[]> = {
  iso: ['M2 9l6-4 6 4v3l-6 4-6-4z', 'M2 9l6 4 6-4', 'M8 13v3'],
  front: ['M2 5h12v6H2z', 'M8 13v2', 'M6 14h4'],
  back: ['M2 5h12v6H2z', 'M8 2v2', 'M6 3h4'],
  left: ['M5 2h6v12H5z', 'M3 8h2', 'M3 6v4'],
  right: ['M5 2h6v12H5z', 'M11 8h2', 'M12 6v4'],
  top: ['M3 3h10v10H3z', 'M8 1v2', 'M6 2h4'],
  bottom: ['M3 3h10v10H3z', 'M8 15v-2', 'M6 14h4'],
}

/** The key that reaches the same view from the canvas, shown in the tooltip the way wx shows a menu
 *  accelerator next to the item. */
const keys: Record<ViewName, string> = {
  iso: '0',
  front: '1',
  back: '2',
  left: '3',
  right: '4',
  top: '5',
  bottom: '6',
}

const labels: Record<ViewName, string> = {
  iso: 'view.iso',
  front: 'view.front',
  back: 'view.back',
  left: 'view.left',
  right: 'view.right',
  top: 'view.top',
  bottom: 'view.bottom',
}
</script>

<template>
  <div class="views">
    <button
      v-for="name in VIEW_NAMES"
      :key="name"
      class="btn"
      :data-view="name"
      :title="`${t(labels[name])} (${keys[name]})`"
      :aria-label="t(labels[name])"
      @click="emit('view', name)"
    >
      <svg viewBox="0 0 16 16" aria-hidden="true">
        <path v-for="(d, i) in icons[name]" :key="i" :d="d" />
      </svg>
    </button>
    <div class="sep" />
    <button
      class="btn"
      :class="{ on: grid }"
      data-view-grid
      :title="`${t('view.grid')} (G)`"
      :aria-label="t('view.grid')"
      @click="emit('grid', !grid)"
    >
      <svg viewBox="0 0 16 16" aria-hidden="true">
        <path d="M2 4h12M2 8h12M2 12h12M4 2v12M8 2v12M12 2v12" />
      </svg>
    </button>
  </div>
</template>

<style scoped>
.views {
  position: absolute;
  right: 10px;
  bottom: 10px;
  display: flex;
  align-items: center;
  gap: 2px;
  padding: 3px;
  background: rgba(30, 33, 39, 0.92);
  border: 1px solid #343944;
  border-radius: 8px;
  z-index: 5;
}

.btn {
  display: grid;
  place-items: center;
  width: 26px;
  height: 26px;
  padding: 0;
  color: #b9c2d0;
  background: transparent;
  border: none;
  border-radius: 5px;
  cursor: pointer;
}

.btn:hover {
  background: #2f3540;
  color: #e6ebf3;
}

.btn.on {
  color: #ffb257;
  background: #33291c;
}

.btn:focus-visible {
  outline: 1px solid #6e7f96;
  outline-offset: 1px;
}

svg {
  width: 16px;
  height: 16px;
  fill: none;
  stroke: currentColor;
  stroke-width: 1.2;
  stroke-linecap: round;
  stroke-linejoin: round;
}

.sep {
  width: 1px;
  height: 18px;
  margin: 0 2px;
  background: #343944;
}
</style>
