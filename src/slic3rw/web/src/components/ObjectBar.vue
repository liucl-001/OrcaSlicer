<!-- Copyright (c) 2026 liucl
     slic3rw is licensed under Mulan PSL v2.
     You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
     See the LICENSE file in src/slic3rw for the full text. -->
<script setup lang="ts">
// The object manipulation bar: move, rotate, scale. In the wx plater these are the three buttons of
// the gizmo that appears once an object is selected; the same object is dragged by the same three
// handles here, and pressing the active one again puts the gizmo away.

import { GIZMO_MODES } from '../lib/gizmo'
import type { GizmoMode, GizmoStep } from '../lib/gizmo'
import { useI18n } from '../composables/i18n'

const props = defineProps<{ mode: GizmoMode }>()

const emit = defineEmits<{ (e: 'mode', mode: GizmoMode): void }>()

const { t } = useI18n()

const labels: Record<GizmoStep, string> = {
  move: 'gizmo.move',
  rotate: 'gizmo.rotate',
  scale: 'gizmo.scale',
}

/** 16-unit strokes: a four-way arrow, a turn about an axis, a diagonal resize. */
const icons: Record<GizmoStep, string[]> = {
  move: ['M8 1.5v13', 'M8 1.5l-1.8 1.8', 'M8 1.5l1.8 1.8', 'M8 14.5l-1.8-1.8', 'M8 14.5l1.8-1.8', 'M1.5 8h13', 'M1.5 8l1.8-1.8', 'M1.5 8l1.8 1.8', 'M14.5 8l-1.8-1.8', 'M14.5 8l-1.8 1.8'],
  rotate: ['M12.6 5.2A5.2 5.2 0 1 0 13 9.4', 'M13.4 2.2v3.2h-3.2'],
  scale: ['M2 14L13.4 2.6', 'M9.4 2.6h4v4', 'M6.6 13.4h-4v-4'],
}

function pick(step: GizmoStep) {
  emit('mode', props.mode === step ? null : step)
}
</script>

<template>
  <div class="objbar" role="toolbar">
    <button
      v-for="step in GIZMO_MODES"
      :key="step"
      class="btn"
      :class="{ on: mode === step }"
      :data-gizmo="step"
      :title="t(labels[step])"
      :aria-label="t(labels[step])"
      :aria-pressed="mode === step"
      @click="pick(step)"
    >
      <svg viewBox="0 0 16 16" aria-hidden="true">
        <path v-for="(d, index) in icons[step]" :key="index" :d="d" />
      </svg>
    </button>
  </div>
</template>

<style scoped>
.objbar {
  position: absolute;
  left: 50%;
  bottom: 10px;
  display: flex;
  align-items: center;
  gap: 2px;
  padding: 3px;
  transform: translateX(-50%);
  background: rgba(30, 33, 39, 0.92);
  border: 1px solid #343944;
  border-radius: 8px;
  z-index: 4;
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
</style>
