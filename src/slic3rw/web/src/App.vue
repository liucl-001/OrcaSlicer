<!-- Copyright (c) 2026 liucl
     slic3rw is licensed under Mulan PSL v2.
     You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
     See the LICENSE file in src/slic3rw for the full text. -->
<script setup lang="ts">
// The wx main window, page by page: three tabs (Prepare / Preview / Device), and each tab is a screen
// of its own. The layout rules behind this are in docs/decisions.md D-026 and D-027:
//
//   Prepare  canvas with the tool column and the plate strip under it · parameter panel
//   Preview  the G-code view: its own control column on the left, the toolpath on the canvas
//   Device   the machine list and the filament slots, nothing else
//
// There is no standing left rail any more: the file verbs live behind "File" in the top bar, the
// plates sit under the canvas they belong to, and the G-code view keeps its slider, legend and
// thumbnail in a column of its own rather than sharing one with the file verbs.
//
// The bottom of the window is a single status line, not three stacked bands. The log opens over the
// canvas from that line when asked; it is not a permanent empty strip.
//
// The path fields stand in for the wx file dialogs: a page cannot open a native file picker for a
// path on the service's disk, so a path is typed until the service grows a browse endpoint.
import { computed, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import Notifications from './components/Notifications.vue'
import ContextMenu from './components/ContextMenu.vue'
import DevicePage from './components/DevicePage.vue'
import FileMenu from './components/FileMenu.vue'
import LayerHeightPanel from './components/LayerHeightPanel.vue'
import ObjectBar from './components/ObjectBar.vue'
import PlateBar from './components/PlateBar.vue'
import PreviewBar from './components/PreviewBar.vue'
import RightPanel from './components/RightPanel.vue'
import StatusBar from './components/StatusBar.vue'
import ToolColumn from './components/ToolColumn.vue'
import TopBar from './components/TopBar.vue'
import Viewport from './components/Viewport.vue'
import ViewBar from './components/ViewBar.vue'
import { viewForKey } from './lib/view'
import type { ViewName } from './lib/view'
import { useWorkbench } from './composables/workbench'
import { useI18n } from './composables/i18n'

const wb = useWorkbench()
const { t } = useI18n()

const layersShown = computed(() => (wb.previewKind.value === 'layer' ? wb.shownLayers.value : null))

// Camera views live in the canvas, but the buttons and the keyboard are outside it, so the canvas is
// driven through the handle it exposes.
const canvas = ref<InstanceType<typeof Viewport> | null>(null)
const grid = ref(true)

/** The log is a drawer, closed by default: a status line is enough until something goes wrong. */
const logOpen = ref(false)

/** Variable layer height edits one object, so the panel opens on the selection and reads its ranges
 *  from the service rather than keeping a second copy of them here. */
const layerHeightOpen = ref(false)

function openLayerHeight() {
  if (wb.selected.value === null) return
  layerHeightOpen.value = true
  void wb.refreshLayerRanges()
}

const lastLog = computed(() => wb.log.value[0] ?? null)

const onDevice = computed(() => wb.stage.value === 'device')
const onPreview = computed(() => wb.stage.value === 'preview')

function setView(name: ViewName) {
  canvas.value?.view(name)
}

/** 1–6 and 0 switch views and G toggles the grid, as the wx canvas does. Keys typed into a field are
 *  that field's, and a modifier means a shortcut we do not own. */
function onKey(event: KeyboardEvent) {
  if (event.altKey || event.ctrlKey || event.metaKey) return
  const target = event.target as HTMLElement | null
  if (target && /^(INPUT|TEXTAREA|SELECT)$/.test(target.tagName)) return
  if (event.key === 'g' || event.key === 'G') {
    grid.value = !grid.value
    return
  }
  if (event.key === 'f' || event.key === 'F') {
    canvas.value?.fit()
    return
  }
  const name = viewForKey(event.key)
  if (name) setView(name)
}

onMounted(() => {
  wb.start()
  window.addEventListener('keydown', onKey)
})

// Opening the G-code tab loads what it draws, the way pressing the tab in the wx app shows the
// result immediately instead of an empty plate waiting for a button.
watch(onPreview, (now) => {
  if (now) void wb.enterPreview()
})
onBeforeUnmount(() => window.removeEventListener('keydown', onKey))
</script>

<template>
  <div class="app">
    <TopBar
      v-model:stage="wb.stage.value"
      v-model:printer="wb.printer.value"
      v-model:process="wb.process.value"
      v-model:filament="wb.filament.value"
      :connected="wb.connected.value"
      :busy="wb.busy.value"
      :presets="wb.presets.value"
      @apply-presets="wb.applyPresets"
      @slice="wb.slice"
      @cancel="wb.cancel"
    >
      <template #menu>
        <FileMenu :wb="wb" />
      </template>
    </TopBar>

    <div class="body">
      <!-- Device is a screen of its own: no parameter tree, no canvas. -->
      <DevicePage v-if="onDevice" :wb="wb" />

      <template v-else>
        <div class="center" :class="{ gcode: onPreview }">
          <!-- The G-code view owns its controls: slider, modes, legend and the embedded thumbnail sit
               in a column down the left of the toolpath instead of under it (D-027). -->
          <PreviewBar
            v-if="onPreview"
            column
            :kind="wb.previewKind.value"
            :preview="wb.preview.value"
            :toolpath="wb.toolpath.value"
            :role-visible="wb.roleVisible.value"
            :thumbnail="wb.thumbnail.value"
            :layer-limit="wb.layerLimit.value"
            :current-z="wb.currentLayerZ.value"
            :show-travel="wb.showTravel.value"
            :busy="wb.previewBusy.value"
            :percent="wb.percent.value"
            :phase="wb.phase.value"
            :idle="wb.idle.value"
            :gcode-path="wb.gcodePath.value"
            :statistics="wb.statistics.value"
            @update:layer-limit="wb.layerLimit.value = $event"
            @update:show-travel="wb.showTravel.value = $event"
            @slice="wb.slice"
            @layers="wb.showLayers"
            @toolpath="wb.showToolpath"
            @seam="wb.showSeam"
            @overhang="wb.showOverhang"
            @supports="wb.showSupports"
            @toggle-role="wb.toggleRole"
            @off="wb.clearPreview"
          />

          <div class="canvas">
            <Viewport
              ref="canvas"
              :bed="wb.bed.value"
      :bed-svg="wb.bedSvg.value"
              :meshes="wb.meshes.value"
              :layers="layersShown"
              :toolpath="wb.previewKind.value === 'toolpath' ? wb.toolpath.value : null"
              :toolpath-limit="wb.layerLimit.value"
              :role-visible="wb.roleVisible.value"
              :seam="wb.previewKind.value === 'seam' ? wb.seam.value : null"
              :overhang="wb.previewKind.value === 'overhang' ? wb.overhangFaces.value : null"
              :supports="wb.previewKind.value === 'supports' ? wb.supports.value : []"
              :show-travel="wb.showTravel.value"
              :selected="wb.selected.value"
              :show-grid="grid"
              :gizmo="wb.gizmo.value"
              :hide-objects="onPreview"
              @select="wb.selectObject"
              @menu="wb.openMenu"
              @transform="wb.applyTransform"
            />
            <!-- The modelling toolbar belongs to Prepare; the G-code view looks at a result. -->
            <ToolColumn
              v-if="!onPreview"
              :on-arrange="wb.arrange"
              :on-add-plate="wb.addPlate"
              :on-load="wb.loadModel"
              :on-orient="wb.orient"
              :on-more="() => wb.addInstance(1)"
              :on-fewer="() => wb.removeInstance(1)"
              :on-split-objects="() => wb.split('objects')"
              :on-split-volumes="() => wb.split('parts')"
              :on-layer-height="openLayerHeight"
              :has-selection="wb.selected.value !== null"
              :gizmo="wb.gizmo.value"
              :on-gizmo="wb.setGizmo"
            />
            <LayerHeightPanel
              v-if="!onPreview && layerHeightOpen && wb.selected.value !== null"
              :ranges="wb.layerRanges.value"
              :on-apply="wb.setLayerHeight"
              :on-clear="wb.clearLayerHeights"
              :on-close="() => (layerHeightOpen = false)"
            />
            <ObjectBar
              v-if="!onPreview && wb.selected.value !== null"
              :mode="wb.gizmo.value"
              @mode="wb.setGizmo"
            />
            <ViewBar :grid="grid" @view="setView" @grid="grid = $event" />
            <div class="stage-label">{{ t(`app.stage.${wb.stage.value}`) }}</div>
          </div>

          <!-- The plates belong to the canvas they hold, so the strip sits under it on Prepare only. -->
          <PlateBar
            v-if="!onPreview"
            :plates="wb.plates.value"
            :busy="wb.busy.value"
            :name="wb.plateName.value"
            @update:name="wb.plateName.value = $event"
            @add="wb.addPlate"
            @select="wb.selectPlate"
            @duplicate="wb.duplicatePlate"
            @remove="wb.removePlate"
            @rename="wb.renamePlate"
          />
        </div>

        <RightPanel :wb="wb" />
      </template>
    </div>

    <StatusBar
      :connected="wb.connected.value"
      :busy="wb.busy.value"
      :percent="wb.percent.value"
      :phase="wb.phase.value"
      :last="lastLog"
      :open="logOpen"
      @toggle-log="logOpen = !logOpen"
    />

    <div v-if="logOpen" class="drawer">
      <div class="lines">
        <span v-for="line in wb.log.value" :key="line.time + line.text" class="line">
          <i>{{ line.time }}</i> {{ line.text }}
        </span>
        <span v-if="!wb.log.value.length" class="line">{{ t('log.empty') }}</span>
      </div>
      <button class="close" data-action="close-log" @click="logOpen = false">✕</button>
    </div>

    <Notifications />
    <ContextMenu
      v-if="wb.menu.value"
      :items="wb.menuItems.value"
      :x="wb.menu.value.x"
      :y="wb.menu.value.y"
      @pick="wb.pickMenu"
      @close="wb.closeMenu"
    />
  </div>
</template>

<style scoped>
.app {
  position: relative;
  display: flex;
  flex-direction: column;
  height: 100%;
  overflow: hidden;
  background: #16181c;
}

.body {
  display: flex;
  flex: 1;
  min-height: 0;
}

.center {
  display: flex;
  flex-direction: column;
  flex: 1;
  min-width: 0;
  min-height: 0;
}

/* The G-code view is a row: the controls it owns on the left, the toolpath filling the rest. */
.center.gcode {
  flex-direction: row;
}

.canvas {
  position: relative;
  flex: 1;
  min-height: 0;
}

.stage-label {
  position: absolute;
  right: 12px;
  top: 12px;
  padding: 3px 8px;
  font-size: 11px;
  color: #8b95a3;
  background: rgba(24, 26, 30, 0.9);
  border: 1px solid #2c2f36;
  border-radius: 5px;
}

/* The log opens over the workbench, anchored to the status line that owns it. */
.drawer {
  position: absolute;
  right: 0;
  bottom: 26px;
  left: 0;
  display: flex;
  max-height: 220px;
  overflow: hidden;
  background: #14161a;
  border-top: 1px solid #2c2f36;
}

.lines {
  display: flex;
  flex: 1;
  flex-direction: column-reverse;
  overflow-y: auto;
  padding: 6px 34px 6px 12px;
  font-size: 11px;
  color: #8b95a3;
}

.line i {
  margin-right: 6px;
  color: #5c6674;
  font-style: normal;
}

.close {
  position: absolute;
  right: 6px;
  top: 4px;
  padding: 2px 6px;
  font-size: 11px;
  color: #8b95a3;
  background: transparent;
  border: none;
  cursor: pointer;
}
</style>
