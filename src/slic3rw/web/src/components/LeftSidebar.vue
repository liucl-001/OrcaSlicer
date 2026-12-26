// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The left column: the file and project verbs, and what the machine is currently set to.
//
// In the wx app these live in the File menu and the "Printer / Filament / Process" boxes; a page has
// no menu bar, so they become one visible column rather than a row of inputs under the canvas. Keeping
// them here means the canvas owns nothing but the model, and the bottom of the window is left to the
// status bar (D-026).
//
// The paths are typed, not browsed: a page cannot open a native file dialog for a path on the
// service's disk. That stands in for the wx dialogs until the service grows a browse endpoint, and
// the hint says so instead of pretending the field is the real thing.
import PlateBar from './PlateBar.vue'
import type { useWorkbench } from '../composables/workbench'
import { useI18n } from '../composables/i18n'

defineProps<{ wb: ReturnType<typeof useWorkbench> }>()
const emit = defineEmits<{ (e: 'device'): void }>()

const { t } = useI18n()
</script>

<template>
  <aside class="side">
    <section class="group">
      <h3>{{ t('section.project') }}</h3>
      <label class="field">
        <span>{{ t('path.model') }}</span>
        <input
          :value="wb.modelPath.value"
          class="path"
          :title="t('path.hint')"
          data-field="model-path"
          @input="wb.modelPath.value = ($event.target as HTMLInputElement).value"
        />
      </label>
      <button class="btn wide" :disabled="wb.busy.value" data-action="import" @click="wb.loadModel()">
        {{ t('action.import') }}
      </button>

      <label class="field">
        <span>{{ t('path.project') }}</span>
        <input
          :value="wb.projectPath.value"
          class="path"
          data-field="project-path"
          @input="wb.projectPath.value = ($event.target as HTMLInputElement).value"
        />
      </label>
      <div class="row">
        <button class="btn" :disabled="wb.busy.value" data-action="new" @click="wb.newProject()">
          {{ t('action.new') }}
        </button>
        <button class="btn" :disabled="wb.busy.value" data-action="open" @click="wb.openProject()">
          {{ t('action.open') }}
        </button>
        <button class="btn" :disabled="wb.busy.value" data-action="save" @click="wb.saveProject()">
          {{ t('action.save') }}
        </button>
      </div>

      <label class="field">
        <span>{{ t('path.output') }}</span>
        <input
          :value="wb.outDir.value"
          class="path"
          data-field="output-dir"
          @input="wb.outDir.value = ($event.target as HTMLInputElement).value"
        />
      </label>
    </section>

    <section class="group">
      <h3>{{ t('kv.printer') }}</h3>
      <dl class="kv">
        <dt>{{ t('kv.printer') }}</dt>
        <dd :title="wb.printer.value">{{ wb.printer.value || '—' }}</dd>
        <dt>{{ t('kv.process') }}</dt>
        <dd :title="wb.process.value">{{ wb.process.value || '—' }}</dd>
        <dt>{{ t('kv.filament') }}</dt>
        <dd :title="wb.filament.value">{{ wb.filament.value || '—' }}</dd>
      </dl>
      <button class="btn wide" data-action="device" @click="emit('device')">
        {{ t('app.stage.device') }}
      </button>
    </section>

    <section class="group grow">
      <h3>{{ t('section.plates') }}</h3>
      <PlateBar
        :plates="wb.plates.value"
        :busy="wb.busy.value"
        :name="wb.plateName.value"
        column
        @update:name="wb.plateName.value = $event"
        @add="wb.addPlate"
        @select="wb.selectPlate"
        @duplicate="wb.duplicatePlate"
        @remove="wb.removePlate"
        @rename="wb.renamePlate"
      />
    </section>
  </aside>
</template>

<style scoped>
.side {
  display: flex;
  flex-direction: column;
  width: 236px;
  flex: 0 0 236px;
  min-height: 0;
  overflow-y: auto;
  background: #1b1d22;
  border-right: 1px solid #2c2f36;
}

.group {
  display: flex;
  flex-direction: column;
  gap: 6px;
  padding: 10px 10px 12px;
  border-bottom: 1px solid #23262d;
}

.group.grow {
  flex: 1;
  min-height: 0;
  border-bottom: none;
}

h3 {
  margin: 0;
  font-size: 11px;
  font-weight: 600;
  letter-spacing: 0.04em;
  color: #8b95a3;
  text-transform: uppercase;
}

.field {
  display: flex;
  flex-direction: column;
  gap: 3px;
}

.field span {
  font-size: 10px;
  color: #77808d;
}

.path {
  width: 100%;
  min-width: 0;
  padding: 4px 7px;
  font-size: 11px;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 5px;
}

.row {
  display: flex;
  gap: 5px;
}

.btn {
  flex: 1;
  padding: 5px 8px;
  font-size: 11px;
  color: var(--fg);
  background: #272b32;
  border: 1px solid #333844;
  border-radius: 5px;
  cursor: pointer;
}

.btn.wide {
  width: 100%;
}

.btn:disabled {
  opacity: 0.5;
  cursor: not-allowed;
}

.kv {
  display: grid;
  grid-template-columns: 46px 1fr;
  gap: 3px 8px;
  margin: 0;
  font-size: 11px;
}

.kv dt {
  color: #77808d;
}

.kv dd {
  margin: 0;
  overflow: hidden;
  color: var(--fg);
  text-overflow: ellipsis;
  white-space: nowrap;
}
</style>
