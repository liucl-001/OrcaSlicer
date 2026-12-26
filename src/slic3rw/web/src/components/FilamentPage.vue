// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The Filament page (wx TabFilament): one row per slot the machine can load, with the colour it will
// print in, its temperatures and the preset behind it. The colour comes from the plate's own
// filament_colour list — filament presets ship with an empty colour, so a page that read the preset
// would show every slot grey.
import { computed } from 'vue'
import type { FilamentSlot, PresetItem } from '../lib/slicer'
import { useI18n } from '../composables/i18n'

const { t } = useI18n()

const props = defineProps<{
  slots: FilamentSlot[]
  extruders: number
  nozzles: number
  presets: PresetItem[]
  busy: boolean
}>()

const emit = defineEmits<{
  (e: 'set-slot', slot: number, name: string): void
}>()

/** System presets first then user ones, the same order the wx combo lists them in. */
const options = computed(() => [...props.presets].sort((a, b) => Number(a.source === 'user') - Number(b.source === 'user')))

const system = computed(() => props.presets.filter((p) => p.source === 'system').length)
</script>

<template>
  <section class="filaments">
    <div class="summary">
      {{ t('filament.summary', { slots: slots.length, extruders, nozzles }) }}
      <span class="muted">{{ t('filament.system', { count: system }) }}</span>
    </div>

    <div v-if="!slots.length" class="empty">{{ t('filament.empty') }}</div>

    <div v-for="slot in slots" :key="slot.index" class="slot" :data-slot="slot.index">
      <span class="swatch" :style="{ background: slot.colour || '#444' }" :title="slot.colour || ''" />
      <div class="text">
        <div class="name">{{ slot.name }}</div>
        <div class="meta">
          {{ slot.type || t('filament.unknown') }} ·
          {{ t('filament.temps', { nozzle: slot.nozzle_temp ?? '—', bed: slot.bed_temp ?? '—' }) }}
          <span v-if="slot.cost"> · {{ t('filament.cost', { cost: slot.cost }) }}</span>
        </div>
      </div>
      <select
        class="pick"
        :value="slot.name"
        :disabled="busy"
        @change="emit('set-slot', slot.index, ($event.target as HTMLSelectElement).value)"
      >
        <option v-for="item in options" :key="item.name" :value="item.name">{{ item.name }}</option>
      </select>
    </div>
  </section>
</template>

<style scoped>
.filaments {
  display: flex;
  flex-direction: column;
  gap: 5px;
}

.summary {
  font-size: 11px;
  color: #8b95a3;
}

.muted {
  color: #5f6875;
}

.slot {
  display: grid;
  grid-template-columns: 14px 1fr;
  gap: 2px 8px;
  padding: 6px;
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 6px;
}

.swatch {
  width: 14px;
  height: 14px;
  margin-top: 2px;
  border: 1px solid #00000055;
  border-radius: 3px;
}

.name {
  font-size: 11px;
}

.meta {
  font-size: 10px;
  color: #8b95a3;
}

.pick {
  grid-column: 1 / span 2;
  width: 100%;
  margin-top: 4px;
  padding: 3px 5px;
  font-size: 11px;
  color: var(--fg);
  background: #1c1f25;
  border: 1px solid #333844;
  border-radius: 4px;
}

.empty {
  padding: 10px;
  font-size: 12px;
  color: #8b95a3;
  background: #1e2127;
  border: 1px dashed #333844;
  border-radius: 6px;
}
</style>
