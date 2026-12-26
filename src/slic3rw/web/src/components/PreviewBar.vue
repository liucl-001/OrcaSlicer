// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The bottom strip of the wx Preview tab: the layer slider, the preview options and the legend.
// The legend in the wx app is built from the extrusion roles the G-code processor produced. The
// service currently returns one undifferentiated "extrusion" stream, so the legend can only show
// what exists plus what it is waiting for — inventing role colours the data cannot back would be
// worse than an empty legend.

import type { LayerPreview } from '../lib/slicer'
import type { PreviewKind } from '../composables/workbench'

defineProps<{
  kind: PreviewKind
  preview: LayerPreview | null
  layerLimit: number
  currentZ: number | null
  showTravel: boolean
  busy: boolean
  percent: number
  phase: string
  idle: boolean
  gcodePath: string
}>()

const emit = defineEmits<{
  (e: 'update:layerLimit', value: number): void
  (e: 'update:showTravel', value: boolean): void
  (e: 'layers'): void
  (e: 'seam'): void
  (e: 'overhang'): void
  (e: 'supports'): void
  (e: 'off'): void
}>()

/** One handler per mode, so the emit stays typed instead of switching on a string. */
function pick(id: PreviewKind) {
  if (id === 'layer') emit('layers')
  else if (id === 'seam') emit('seam')
  else if (id === 'overhang') emit('overhang')
  else if (id === 'supports') emit('supports')
  else emit('off')
}

const modes: { id: PreviewKind; title: string }[] = [
  { id: 'layer', title: '层' },
  { id: 'seam', title: '接缝' },
  { id: 'overhang', title: '悬垂' },
  { id: 'supports', title: '支撑' },
]
</script>

<template>
  <footer class="previewbar">
    <div class="slider" v-if="kind === 'layer' && preview">
      <span class="label">第 {{ layerLimit }} / {{ preview.layer_count }} 层</span>
      <input
        type="range"
        min="1"
        :max="preview.layer_count"
        :value="layerLimit"
        data-control="layer-slider"
        @input="emit('update:layerLimit', Number(($event.target as HTMLInputElement).value))"
      />
      <span class="label">Z {{ currentZ?.toFixed(2) ?? '—' }} mm</span>
    </div>
    <div class="slider" v-else-if="!idle">
      <span class="label">{{ phase || '切片中' }} {{ percent }}%</span>
      <progress :value="percent" max="100" />
    </div>
    <div class="slider" v-else>
      <span class="label">{{ gcodePath || '尚无 G-code' }}</span>
    </div>

    <div class="chips">
      <button
        v-for="mode in modes"
        :key="mode.id"
        class="chip"
        :class="{ active: kind === mode.id }"
        :data-preview="mode.id"
        :disabled="busy"
        @click="pick(mode.id)"
      >
        {{ mode.title }}
      </button>
      <button class="chip" :class="{ active: kind === 'none' }" :disabled="busy" @click="emit('off')">关闭</button>
      <label class="check">
        <input
          type="checkbox"
          :checked="showTravel"
          @change="emit('update:showTravel', ($event.target as HTMLInputElement).checked)"
        />
        空驶
      </label>
    </div>

    <div class="legend">
      <span class="item"><i class="swatch extrusion" />挤出</span>
      <span class="item"><i class="swatch support" />支撑</span>
      <span class="item"><i class="swatch travel" />空驶</span>
      <span class="item todo" title="需 layer.preview 按角色分色，或 estimate/job.stats">图例分色 + 时间/材料统计：待接口</span>
    </div>
  </footer>
</template>

<style scoped>
.previewbar {
  display: flex;
  align-items: center;
  gap: 14px;
  padding: 8px 12px;
  background: #1b1d22;
  border-top: 1px solid #2c2f36;
}

.slider {
  display: flex;
  align-items: center;
  gap: 8px;
  flex: 1;
  min-width: 0;
}

.slider input[type='range'] {
  flex: 1;
  min-width: 80px;
}

.slider progress {
  flex: 1;
  height: 6px;
}

.label {
  font-size: 11px;
  color: #8b95a3;
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
}

.chips {
  display: flex;
  align-items: center;
  gap: 4px;
}

.chip {
  padding: 4px 10px;
  font-size: 12px;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 5px;
  cursor: pointer;
}

.chip.active {
  border-color: #4c8bf5;
  color: #fff;
}

.chip:disabled {
  opacity: 0.5;
  cursor: not-allowed;
}

.check {
  display: flex;
  align-items: center;
  gap: 4px;
  font-size: 11px;
  color: #8b95a3;
}

.legend {
  display: flex;
  align-items: center;
  gap: 10px;
  font-size: 11px;
  color: #8b95a3;
}

.item {
  display: flex;
  align-items: center;
  gap: 4px;
  white-space: nowrap;
}

.swatch {
  width: 10px;
  height: 10px;
  border-radius: 2px;
}

.swatch.extrusion {
  background: #4c8bf5;
}

.swatch.support {
  background: #54d38a;
}

.swatch.travel {
  background: #6b7280;
}

.item.todo {
  color: #6b7280;
}
</style>
