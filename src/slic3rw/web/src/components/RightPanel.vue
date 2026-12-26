// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The parameter panel of the wx app (src/slic3r/GUI/Tab.cpp: TabCtrl over TabPrint / TabPrintObject /
// TabPrintLayer / TabFilament / TabPrinter), with the same five pages in the same order.
//
// The Global, Materials and Printer pages are the settings tree driven by preset.schema, exactly as
// the wx pages are driven by ConfigOptionDef — no hand-written subset. Materials and Printer also
// carry the page-specific list the wx tab puts above its tree: the filament slots and the machines.
//
// The transform block stands in for the canvas gizmos (GLGizmoMove/Rotate/Scale); the values go
// through object.transform, which is the same path the gizmos end up in.

import FilamentPage from './FilamentPage.vue'
import PrinterPage from './PrinterPage.vue'
import SettingsTree from './SettingsTree.vue'
import { watch } from 'vue'
import type { ParamPage } from '../composables/workbench'
import type { useWorkbench } from '../composables/workbench'
import { useI18n } from '../composables/i18n'

const props = defineProps<{ wb: ReturnType<typeof useWorkbench> }>()

const { t } = useI18n()

/** Each of the three settings pages edits a different preset, so opening one loads that preset's
 *  option set and values. The wx tabs do the same switch when they are selected. */
watch(
  () => props.wb.page.value,
  (page) => {
    const kind = page === 'filament' ? 'filament' : page === 'printer' ? 'printer' : 'process'
    if (page !== 'objects' && page !== 'layer' && props.wb.schemaKind.value !== kind)
      props.wb.switchSettings(kind)
  },
)

const pages: { id: ParamPage; key: string }[] = [
  { id: 'global', key: 'page.global' },
  { id: 'objects', key: 'page.objects' },
  { id: 'layer', key: 'page.layer' },
  { id: 'filament', key: 'page.filament' },
  { id: 'printer', key: 'page.printer' },
]

function box(b: { min: [number, number, number]; max: [number, number, number] }): string {
  const size = b.max.map((v, i) => (v - b.min[i]).toFixed(1))
  return `${size[0]} × ${size[1]} × ${size[2]}`
}
</script>

<template>
  <aside class="panel">
    <nav class="tabs">
      <button
        v-for="item in pages"
        :key="item.id"
        class="tab"
        :class="{ active: wb.page.value === item.id }"
        :data-page="item.id"
        @click="wb.page.value = item.id"
      >
        {{ t(item.key) }}
      </button>
    </nav>

    <!-- Objects: the list, the transform values the gizmos would drive, and the filament each one
         prints with. -->
    <section v-if="wb.page.value === 'objects'" class="body">
      <div class="objects">
        <div v-if="!wb.state.value?.objects.length" class="empty">{{ t('objects.empty') }}</div>
        <div
          v-for="object in wb.state.value?.objects"
          :key="object.id"
          class="object"
          :class="{ active: wb.selected.value === object.id }"
          :data-object="object.id"
          @click="wb.selectObject(object.id)"
        >
          <span class="name">{{ object.name }}</span>
          <span class="meta">{{ t('objects.meta', { volumes: object.volumes, instances: object.instances }) }}</span>
          <span class="meta">{{ box(object.bbox) }} mm</span>
          <select
            class="filament"
            :data-object-filament="object.id"
            :disabled="wb.busy.value"
            @click.stop
            @change="wb.setObjectFilament(object.id, Number(($event.target as HTMLSelectElement).value))"
          >
            <option v-for="n in Math.max(wb.extruders.value, 1)" :key="n" :value="n">{{ t('objects.filament', { slot: n }) }}</option>
          </select>
          <span class="remove" :title="t('common.remove')" @click.stop="wb.removeObject(object.id)">✕</span>
        </div>
      </div>

      <div class="section-title">`n        {{ t('section.transform') }}<span class="hint">{{ t('section.transform.hint') }}</span>`n      </div>
      <div class="grid-3">
        <input
          class="num"
          type="number"
          :value="wb.move.value.x"
          title="X"
          @input="wb.move.value = { ...wb.move.value, x: Number(($event.target as HTMLInputElement).value) }"
        />
        <input
          class="num"
          type="number"
          :value="wb.move.value.y"
          title="Y"
          @input="wb.move.value = { ...wb.move.value, y: Number(($event.target as HTMLInputElement).value) }"
        />
        <input
          class="num"
          type="number"
          :value="wb.move.value.z"
          title="Z"
          @input="wb.move.value = { ...wb.move.value, z: Number(($event.target as HTMLInputElement).value) }"
        />
      </div>
      <div class="row">
        <button class="btn" :disabled="wb.busy.value || wb.selected.value === null" @click="wb.applyMove()">{{ t('action.move') }}</button>
        <span class="unit">mm</span>
      </div>

      <div class="grid-2">
        <input
          class="num"
          type="number"
          :value="wb.rotateDeg.value"
          :title="t('action.rotate')"
          @input="wb.rotateDeg.value = Number(($event.target as HTMLInputElement).value)"
        />
        <button class="btn" :disabled="wb.busy.value || wb.selected.value === null" @click="wb.applyRotate()">{{ t('action.rotate') }}</button>
      </div>

      <div class="grid-2">
        <input
          class="num"
          type="number"
          step="0.1"
          :value="wb.scaleFactor.value"
          :title="t('action.scale')"
          @input="wb.scaleFactor.value = Number(($event.target as HTMLInputElement).value)"
        />
        <button class="btn" :disabled="wb.busy.value || wb.selected.value === null" @click="wb.applyScale()">{{ t('action.scale') }}</button>
      </div>

      <div class="row">
        <button class="btn" :disabled="wb.busy.value || wb.selected.value === null" @click="wb.duplicate()">{{ t('action.duplicate') }}</button>
      </div>

      <div class="section-title">{{ t('section.plates') }}</div>
      <div class="plates">
        <button
          v-for="plate in wb.plates.value"
          :key="plate.plate"
          class="plate"
          :class="{ active: plate.current }"
          :data-plate="plate.plate"
          @click="wb.selectPlate(plate.plate)"
        >
          {{ t('plate.index', { plate: plate.plate }) }}<span class="count">{{ plate.objects }}</span>
        </button>
        <button class="plate" :disabled="wb.busy.value" @click="wb.addPlate()">＋</button>
      </div>

      <div class="section-title">{{ t('section.missing') }}</div>
      <ul class="todo">
        <li>{{ t('missing.mesh') }}</li>
        <li>{{ t('missing.paint') }}</li>
      </ul>
    </section>

    <!-- Global: the process settings tree, plus which presets are in force. -->
    <section v-else-if="wb.page.value === 'global'" class="body">
      <dl class="kv">
        <dt>{{ t('kv.printer') }}</dt>
        <dd>{{ wb.state.value?.presets.printer ?? '—' }}</dd>
        <dt>{{ t('kv.process') }}</dt>
        <dd>{{ wb.state.value?.presets.process ?? '—' }}</dd>
        <dt>{{ t('kv.filament') }}</dt>
        <dd>{{ wb.state.value?.presets.filaments.join(' / ') || '—' }}</dd>
      </dl>

      <SettingsTree
        :schema="wb.schema.value"
        :kind="wb.schemaKind.value"
        :query="wb.schemaQuery.value"
        :values="wb.configValues.value"
        :busy="wb.busy.value"
        :dirty="wb.dirtyKeys.value"
        @switch="wb.switchSettings"
        @save="wb.savePresets"
        @discard="wb.discardPresets"
        @update:query="wb.schemaQuery.value = $event"
        @set="wb.setOption"
      />
    </section>

    <!-- Materials: the slots the machine can load, then the filament settings tree. -->
    <section v-else-if="wb.page.value === 'filament'" class="body">
      <FilamentPage
        :slots="wb.slots.value"
        :extruders="wb.extruders.value"
        :nozzles="wb.nozzles.value"
        :presets="wb.presets.value?.filament ?? []"
        :busy="wb.busy.value"
        @set-slot="wb.setSlot"
      />
      <div class="section-title">{{ t('section.settings.filament') }}</div>
      <SettingsTree
        :schema="wb.schema.value"
        :kind="wb.schemaKind.value"
        :query="wb.schemaQuery.value"
        :values="wb.configValues.value"
        :busy="wb.busy.value"
        :dirty="wb.dirtyKeys.value"
        @switch="wb.switchSettings"
        @save="wb.savePresets"
        @discard="wb.discardPresets"
        @update:query="wb.schemaQuery.value = $event"
        @set="wb.setOption"
      />
    </section>

    <!-- Printer: the machines, then the printer settings tree. -->
    <section v-else-if="wb.page.value === 'printer'" class="body">
      <PrinterPage
        :printers="wb.printers.value"
        :selected="wb.printer.value"
        :busy="wb.busy.value"
        @choose="wb.choosePrinter"
      />
      <div class="section-title">{{ t('section.settings.printer') }}</div>
      <SettingsTree
        :schema="wb.schema.value"
        :kind="wb.schemaKind.value"
        :query="wb.schemaQuery.value"
        :values="wb.configValues.value"
        :busy="wb.busy.value"
        :dirty="wb.dirtyKeys.value"
        @switch="wb.switchSettings"
        @save="wb.savePresets"
        @discard="wb.discardPresets"
        @update:query="wb.schemaQuery.value = $event"
        @set="wb.setOption"
      />
    </section>

    <section v-else class="body">
      <div class="empty big">
        <p>{{ t('layer.empty') }}</p>
      </div>
    </section>
  </aside>
</template>

<style scoped>
.panel {
  display: flex;
  flex-direction: column;
  min-width: 300px;
  max-width: 360px;
  background: #1b1d22;
  border-left: 1px solid #2c2f36;
}

.tabs {
  display: flex;
  border-bottom: 1px solid #2c2f36;
}

.tab {
  flex: 1;
  padding: 8px 4px;
  font-size: 12px;
  color: #9aa3b0;
  background: transparent;
  border: none;
  border-bottom: 2px solid transparent;
  cursor: pointer;
}

.tab.active {
  color: #fff;
  border-bottom-color: #4c8bf5;
}

.body {
  flex: 1;
  overflow-y: auto;
  padding: 10px;
}

.objects {
  display: flex;
  flex-direction: column;
  gap: 4px;
  margin-bottom: 10px;
}

.object {
  position: relative;
  display: grid;
  grid-template-columns: 1fr auto;
  gap: 2px 6px;
  padding: 6px 22px 6px 8px;
  text-align: left;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 6px;
  cursor: pointer;
}

.object.active {
  border-color: #4c8bf5;
}

.object .name {
  font-size: 12px;
}

.object .meta {
  font-size: 11px;
  color: #8b95a3;
}

.object .filament {
  grid-column: 1 / span 2;
  margin-top: 3px;
  padding: 2px 4px;
  font-size: 10px;
  color: var(--fg);
  background: #1c1f25;
  border: 1px solid #333844;
  border-radius: 4px;
}

.object .remove {
  position: absolute;
  right: 6px;
  top: 6px;
  color: #8b95a3;
}

.section-title {
  margin: 12px 0 6px;
  font-size: 11px;
  letter-spacing: 0.08em;
  color: #8b95a3;
  text-transform: uppercase;
}

.hint {
  margin-left: 6px;
  text-transform: none;
  letter-spacing: 0;
}

.grid-2,
.grid-3 {
  display: grid;
  gap: 4px;
  margin-bottom: 4px;
}

.grid-2 {
  grid-template-columns: 1fr 1fr;
}

.grid-3 {
  grid-template-columns: repeat(3, 1fr);
}

.num {
  min-width: 0;
  padding: 5px 6px;
  font-size: 12px;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 6px;
}

.row {
  display: flex;
  align-items: center;
  gap: 6px;
  margin-bottom: 6px;
}

.unit {
  font-size: 11px;
  color: #8b95a3;
}

.btn {
  flex: 1;
  padding: 5px 8px;
  font-size: 12px;
  color: var(--fg);
  background: #272b32;
  border: 1px solid #333844;
  border-radius: 6px;
  cursor: pointer;
}

.btn:disabled {
  opacity: 0.5;
  cursor: not-allowed;
}

.plates {
  display: flex;
  flex-wrap: wrap;
  gap: 4px;
}

.plate {
  padding: 4px 8px;
  font-size: 11px;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 5px;
  cursor: pointer;
}

.plate.active {
  border-color: #4c8bf5;
}

.plate .count {
  margin-left: 5px;
  padding: 0 4px;
  font-size: 10px;
  color: #8b95a3;
  background: #1a1d22;
  border-radius: 6px;
}

.todo {
  margin: 0;
  padding-left: 16px;
  font-size: 11px;
  line-height: 1.6;
  color: #8b95a3;
}

.empty {
  padding: 10px;
  font-size: 12px;
  color: #8b95a3;
  background: #1e2127;
  border: 1px dashed #333844;
  border-radius: 6px;
}

.empty.big {
  line-height: 1.6;
}

.empty p {
  margin: 0 0 8px;
}

.kv {
  display: grid;
  grid-template-columns: auto 1fr;
  gap: 4px 10px;
  margin: 0 0 8px;
  font-size: 11px;
}

.kv dt {
  color: #8b95a3;
}

.kv dd {
  margin: 0;
  word-break: break-all;
}
</style>

