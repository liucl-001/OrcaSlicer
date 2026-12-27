// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The wx Preview tab's controls: the layer slider, the preview options, the legend and the picture the
// G-code carries.
//
// They live in one component with two shapes. Along the bottom the original stacks them side by side;
// the Preview tab also offers them as a column down the left of the G-code view, which is the shape
// that suits a screen where the toolpath is the only thing being looked at (D-027). Same props, same
// emits, only the direction changes — never a second copy of the legend or the slider.
//
// Unlike the first cut of this bar, the legend is now built from the roles the sliced result really
// contains (toolpath.preview reports them), and clicking an entry hides that role — the same thing
// the wx legend's checkboxes do.
import type { GcodeStatistics, GcodeThumbnail, LayerPreview, ToolpathPreview } from '../lib/slicer'
import { legendFor } from '../lib/roles'
import type { PreviewKind } from '../composables/workbench'
import { useI18n } from '../composables/i18n'

const { t, roleLabel } = useI18n()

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
  statistics?: GcodeStatistics | null
  /** Stack the controls down the left of the G-code view instead of along the bottom. */
  column?: boolean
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
  (e: 'slice'): void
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

const modes: { id: PreviewKind; key: string }[] = [
  { id: 'toolpath', key: 'preview.toolpath' },
  { id: 'layer', key: 'preview.layer' },
  { id: 'seam', key: 'preview.seam' },
  { id: 'overhang', key: 'preview.overhang' },
  { id: 'supports', key: 'preview.supports' },
]

const legend = () => legendFor(props.toolpath?.roles ?? [])
const dataUri = (thumb: GcodeThumbnail) => `data:${thumb.mime ?? 'image/png'};base64,${thumb.base64 ?? ''}`

/** Print time as the wx statistics box writes it: hours and minutes, not seconds. */
function duration(seconds: number): string {
  if (!Number.isFinite(seconds) || seconds <= 0) return '—'
  const total = Math.round(seconds / 60)
  const hours = Math.floor(total / 60)
  const minutes = total % 60
  return hours > 0 ? `${hours}h ${String(minutes).padStart(2, '0')}m` : `${minutes}m`
}

/** Millimetres of filament in metres, and its volume in cm³ — the two figures that make a spool
 *  estimate possible without pretending to know the material's density. */
const metres = (mm: number) => `${(mm / 1000).toFixed(2)} m`
const cubic = (mm3: number) => `${(mm3 / 1000).toFixed(1)} cm³`

/** Filament as the wx box writes it: grams when the material declares a density, and always the
 *  length, because that is what tells you whether the spool has enough left. */
function filamentText(stats: GcodeStatistics): string {
  const length = metres(stats.filament_length_mm)
  return stats.filament_weight_g !== undefined ? `${stats.filament_weight_g.toFixed(1)} g · ${length}` : length
}
</script>

<template>
  <footer class="previewbar" :class="{ column }">
    <!-- Nothing sliced yet: the canvas already says so in the middle, so the rail only carries the
         button that fixes it. -->
    <div v-if="!gcodePath" class="empty" data-control="preview-empty">
      <button class="chip" :disabled="busy" data-action="slice-here" @click="emit('slice')">
        {{ t('preview.slice') }}
      </button>
    </div>

    <!-- The statistics box from the wx Preview tab. -->
    <dl v-else-if="statistics" class="stats" data-control="preview-stats">
      <div><dt>{{ t('stats.time') }}</dt><dd>{{ duration(statistics.time_seconds) }}</dd></div>
      <div><dt>{{ t('stats.filament') }}</dt><dd>{{ filamentText(statistics) }}</dd></div>
      <div><dt>{{ t('stats.volume') }}</dt><dd>{{ cubic(statistics.filament_volume_mm3) }}</dd></div>
      <div><dt>{{ t('stats.travel') }}</dt><dd>{{ metres(statistics.travel_mm) }}</dd></div>
    </dl>
    <div class="slider" v-if="kind === 'toolpath' && toolpath">
      <span class="label">{{ t('preview.layers', { current: layerLimit, total: toolpath.layer_count }) }}</span>
      <input
        type="range"
        min="1"
        :max="toolpath.layer_count"
        :value="layerLimit"
        data-control="layer-slider"
        @input="emit('update:layerLimit', Number(($event.target as HTMLInputElement).value))"
      />
      <span class="label">{{ t('preview.z', { z: toolpath.layers[layerLimit - 1]?.z.toFixed(2) ?? '—' }) }}</span>
    </div>
    <div class="slider" v-else-if="kind === 'layer' && preview">
      <span class="label">{{ t('preview.layers', { current: layerLimit, total: preview.layer_count }) }}</span>
      <input
        type="range"
        min="1"
        :max="preview.layer_count"
        :value="layerLimit"
        data-control="layer-slider"
        @input="emit('update:layerLimit', Number(($event.target as HTMLInputElement).value))"
      />
      <span class="label">{{ t('preview.z', { z: currentZ?.toFixed(2) ?? '—' }) }}</span>
    </div>
    <div class="slider" v-else-if="!idle">
      <span class="label">{{ phase || t('preview.slicing') }} {{ percent }}%</span>
      <progress :value="percent" max="100" />
    </div>
    <div class="slider" v-else>
      <span class="label">{{ gcodePath || t('preview.nogcode') }}</span>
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
        {{ t(mode.key) }}
      </button>
      <button class="chip" :class="{ active: kind === 'none' }" :disabled="busy" @click="emit('off')">
        {{ t('preview.off') }}
      </button>
      <label class="check">
        <input
          type="checkbox"
          :checked="showTravel"
          @change="emit('update:showTravel', ($event.target as HTMLInputElement).checked)"
        />
        {{ t('preview.travel') }}
      </label>
    </div>

    <div v-if="kind === 'toolpath' && toolpath" class="legend">
      <button
        v-for="item in legend()"
        :key="item.id"
        class="item"
        :class="{ off: roleVisible[item.id] === false }"
        :data-role="item.name"
        :title="t('legend.toggle', { label: roleLabel(item.name) })"
        @click="emit('toggle-role', item.id)"
      >
        <i class="swatch" :style="{ background: item.colour }" />{{ roleLabel(item.name) }}
      </button>
    </div>
    <div v-else class="legend">
      <span class="item"><i class="swatch extrusion" />{{ t('legend.extrusion') }}</span>
      <span class="item"><i class="swatch support" />{{ t('legend.support') }}</span>
      <span class="item"><i class="swatch travel" />{{ t('legend.travel') }}</span>
    </div>

    <figure v-if="thumbnail?.found" class="thumb" data-control="gcode-thumbnail" :title="t('thumb.title')">
      <img
        :src="dataUri(thumbnail)"
        :alt="t('thumb.alt', { width: thumbnail.width ?? 0, height: thumbnail.height ?? 0 })"
      />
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
  /* "440×260" must not be clipped to "440×2". */
  white-space: nowrap;
}

/* The G-code view's left column: the same controls, read top to bottom. */
.previewbar.column {
  flex: 0 0 268px;
  flex-direction: column;
  align-items: stretch;
  gap: 10px;
  width: 268px;
  min-height: 0;
  overflow-y: auto;
  padding: 10px 12px;
  background: #1b1d22;
  border-top: none;
  border-right: 1px solid #2c2f36;
}

.previewbar.column .slider {
  flex: 0 0 auto;
  flex-direction: column;
  align-items: stretch;
  gap: 4px;
}

.previewbar.column .chips {
  flex-wrap: wrap;
}

.previewbar.column .legend {
  flex-direction: column;
  align-items: flex-start;
  gap: 3px;
  max-width: none;
}

.previewbar.column .thumb {
  margin-top: auto;
  /* Stacked, so the size caption sits under the picture instead of being squeezed off the right
     edge by it. */
  flex-direction: column;
  align-items: flex-start;
}

.previewbar.column .thumb img {
  width: 100%;
  height: 132px;
}

.empty {
  display: flex;
  flex-direction: column;
  gap: 6px;
  font-size: 11px;
  color: #8b95a3;
}

.empty p {
  margin: 0;
}

.stats {
  display: grid;
  grid-template-columns: repeat(4, minmax(64px, auto));
  gap: 4px 14px;
  margin: 0;
  font-size: 11px;
}

.previewbar.column .stats {
  grid-template-columns: 1fr;
  gap: 2px;
}

.stats div {
  display: flex;
  gap: 6px;
  align-items: baseline;
}

.stats dt {
  color: #77808d;
}

.stats dd {
  margin: 0;
  color: var(--fg);
  font-variant-numeric: tabular-nums;
}
</style>
