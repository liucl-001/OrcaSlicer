// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The File menu (MainFrame.cpp:3008) as a drop-down off the top bar instead of a column on the left.
//
// A page cannot open a native dialog on the service's disk, so the three paths the wx dialogs would
// have filled are typed into the menu itself. That keeps the verbs where the original puts them —
// behind "File" — and keeps the workbench free of a permanent column of controls that only matter
// when you are opening or saving something (D-027).
import { onBeforeUnmount, onMounted, ref } from 'vue'
import type { useWorkbench } from '../composables/workbench'
import { useI18n } from '../composables/i18n'

defineProps<{ wb: ReturnType<typeof useWorkbench> }>()

const { t } = useI18n()

const open = ref(false)
const root = ref<HTMLElement | null>(null)

function toggle() {
  open.value = !open.value
}

/** Close on a click anywhere else, the way a menu behaves — including on another menu's button. */
function onPointerDown(event: PointerEvent) {
  if (!open.value) return
  const target = event.target as Node | null
  if (target && root.value?.contains(target)) return
  open.value = false
}

onMounted(() => document.addEventListener('pointerdown', onPointerDown, true))
onBeforeUnmount(() => document.removeEventListener('pointerdown', onPointerDown, true))

/** Every verb closes the menu after it fires: the next thing the user does is read the result. */
function run(action: () => void) {
  action()
  open.value = false
}
</script>

<template>
  <div ref="root" class="filemenu">
    <button class="trigger" :class="{ active: open }" data-action="file-menu" @click="toggle">
      {{ t('menu.file') }}
    </button>

    <div v-if="open" class="drop">
      <label class="field">
        <span>{{ t('path.model') }}</span>
        <input
          :value="wb.modelPath.value"
          class="path"
          data-field="model-path"
          @input="wb.modelPath.value = ($event.target as HTMLInputElement).value"
        />
      </label>
      <button class="item" :disabled="wb.busy.value" data-action="import" @click="run(wb.loadModel)">
        {{ t('action.import') }}
      </button>

      <hr />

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
        <button class="item" :disabled="wb.busy.value" data-action="new" @click="run(wb.newProject)">
          {{ t('action.new') }}
        </button>
        <button class="item" :disabled="wb.busy.value" data-action="open" @click="run(wb.openProject)">
          {{ t('action.open') }}
        </button>
        <button class="item" :disabled="wb.busy.value" data-action="save" @click="run(wb.saveProject)">
          {{ t('action.save') }}
        </button>
      </div>

      <hr />

      <label class="field">
        <span>{{ t('path.output') }}</span>
        <input
          :value="wb.outDir.value"
          class="path"
          data-field="output-dir"
          @input="wb.outDir.value = ($event.target as HTMLInputElement).value"
        />
      </label>
      <p class="hint">{{ t('path.hint') }}</p>
    </div>
  </div>
</template>

<style scoped>
.filemenu {
  position: relative;
  display: flex;
}

.trigger {
  padding: 6px 12px;
  font-size: 13px;
  color: #9aa3b0;
  background: transparent;
  border: none;
  border-bottom: 2px solid transparent;
  cursor: pointer;
}

.trigger.active {
  color: #fff;
  border-bottom-color: #4c8bf5;
}

.drop {
  position: absolute;
  z-index: 40;
  top: 40px;
  left: 0;
  display: flex;
  flex-direction: column;
  gap: 6px;
  width: 288px;
  padding: 10px;
  background: #1e2127;
  border: 1px solid #333844;
  border-radius: 8px;
  box-shadow: 0 10px 28px rgba(0, 0, 0, 0.45);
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

.item {
  flex: 1;
  padding: 5px 9px;
  font-size: 12px;
  color: var(--fg);
  background: #272b32;
  border: 1px solid #333844;
  border-radius: 5px;
  cursor: pointer;
}

.item:disabled {
  opacity: 0.5;
  cursor: not-allowed;
}

hr {
  width: 100%;
  margin: 2px 0;
  border: none;
  border-top: 1px solid #2c2f36;
}

.hint {
  margin: 0;
  font-size: 10px;
  color: #6b7280;
}
</style>
