// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The bottom strip of the wx Preview tab: the layer slider, the preview options, the legend and the
// picture the G-code carries.
//
// Unlike the first cut of this bar, the legend is now built from the roles the sliced result really
// contains (toolpath.preview reports them), and clicking an entry hides that role — the same thing
// the wx legend's checkboxes do.
import type { GcodeThumbnail, LayerPreview, ToolpathPreview } from '../lib/slicer'
import { legendFor } from '../lib/roles'
import type { PreviewKind } from '../composables/workbench'

const props = defineProps<{
  kind: PreviewKind
  preview: LayerPreview | null
  toolpath: ToolpathPreview | null
  roleVisible: Record<number, boolean>
  thumbnail: GcodeThumbnail | null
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
  (e: 'toolpath'): void
  (e: 'seam'): void
  (e: 'overhang'): void
  (e: 'supports'): void
  (e: 'off'): void
  (e: 'toggle-role', id: number): void
}>()

/** One handler per mode, so the emit stays typed instead of switching on a string. */
function pick(id: PreviewKind) {
  if (id === 'layer') emit('layers')
  else if (id === 'toolpath') emit('toolpath')
  else if (id === 'seam') emit('seam')
  else if (id === 'overhang') emit('overhang')
  else if (id === 'supports') emit('supports')
  else emit('off')
}

const modes: { id: PreviewKind; title: string }[] = [
  { id: 'toolpath', title: '工具路径' },
  { id: 'layer', title: '层' },
  { id: 'seam', title: '接缝' },
  { id: 'overhang', title: '悬垂' },
  { id: 'supports', title: '支撑' },
]

const legend = () => legendFor(props.toolpath?.roles ?? [])
const dataUri = (thumb: GcodeThumbnail) => `data:${thumb.mime ?? 'image/png'};base64,${thumb.base64 ?? ''}`
</script>

<template>
  <footer class="previewbar">
    <div class="slider" v-if="kind === 'toolpath' && toolpath">
      <span class="label">第 {{ layerLimit }} / {{ toolpath.layer_count }} 层</span>
      <input
        type="range"
        min="1"
        :max="toolpath.layer_count"
        :value="layerLimit"
        data-control="layer-slider"
        @input="emit('update:layerLimit', Number(($event.target as HTMLInputElement).value))"
      />
      <span class="label">Z {{ toolpath.layers[layerLimit - 1]?.z.toFixed(2) ?? '—' }} mm</span>
    </div>
    <div class="slider" v-else-if="kind === 'layer' && preview">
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

    <div v-if="kind === 'toolpath' && toolpath" class="legend">
      <button
        v-for="item in legend()"
        :key="item.id"
        class="item"
        :class="{ off: roleVisible[item.id] === false }"
        :data-role="item.name"
        :title="`${item.label}：点击隐藏/显示`"
        @click="emit('toggle-role', item.id)"
      >
        <i class="swatch" :style="{ background: item.colour }" />{{ item.label }}
      </button>
    </div>
    <div v-else class="legend">
      <span class="item"><i class="swatch extrusion" />挤出</span>
      <span class="item"><i class="swatch support" />支撑</span>
      <span class="item"><i class="swatch travel" />空驶</span>
    </div>

    <figure v-if="thumbnail?.found" class="thumb" data-control="gcode-thumbnail" title="G-code 内嵌预览图">
      <img :src="dataUri(thumbnail)" :alt="`G-code 预览图 ${thumbnail.width}×${thumbnail.height}`" />
      <figcaption>{{ thumbnail.width }}×{{ thumbnail.height }}</figcaption>
    </figure>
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
  flex-wrap: wrap;
  align-items: center;
  gap: 8px;
  max-width: 46%;
  font-size: 11px;
  color: #8b95a3;
}

.item {
  display: flex;
  align-items: center;
  gap: 4px;
  padding: 1px 3px;
  font-size: 11px;
  white-space: nowrap;
  color: #8b95a3;
  background: transparent;
  border: none;
  border-radius: 4px;
  cursor: pointer;
}

.item.off {
  opacity: 0.35;
  text-decoration: line-through;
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

.thumb {
  display: flex;
  align-items: center;
  gap: 6px;
  margin: 0;
}

.thumb img {
  width: 48px;
  height: 48px;
  object-fit: contain;
  background: #0f1114;
  border: 1px solid #2c2f36;
  border-radius: 4px;
  image-rendering: pixelated;
}

.thumb figcaption {
  font-size: 10px;
  color: #8b95a3;
}
</style>
