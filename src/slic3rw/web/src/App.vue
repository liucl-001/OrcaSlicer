<!-- Copyright (c) 2026 liucl
     slic3rw is licensed under Mulan PSL v2.
     You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
     See the LICENSE file in src/slic3rw for the full text. -->
<script setup lang="ts">
// The shell of the wx main window, ported page by page: top bar, canvas with the tool column over it,
// parameter panel on the right, preview strip along the bottom. docs/gui-parity.md is the list this
// layout is copied from; anything on screen should be traceable to a row there.
//
// The path strip under the top bar stands in for the wx file dialogs. A page cannot open a native file
// picker for a path on the service's disk, so a path has to be typed until the service grows a browse
// endpoint. It is marked as a stand-in rather than dressed up as the real thing.
import { computed, onMounted } from 'vue'
import PlateBar from './components/PlateBar.vue'
import PreviewBar from './components/PreviewBar.vue'
import RightPanel from './components/RightPanel.vue'
import ToolColumn from './components/ToolColumn.vue'
import TopBar from './components/TopBar.vue'
import Viewport from './components/Viewport.vue'
import { useWorkbench } from './composables/workbench'
import { useI18n } from './composables/i18n'

const wb = useWorkbench()
const { t } = useI18n()

const layersShown = computed(() => (wb.previewKind.value === 'layer' ? wb.shownLayers.value : null))

onMounted(() => wb.start())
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
    />

    <div v-if="wb.error.value" class="errorbar">
      {{ wb.error.value }}
      <button class="close" @click="wb.error.value = ''">✕</button>
    </div>

    <div class="middle">
      <div class="canvas">
        <Viewport
          :bed="wb.bed.value"
          :meshes="wb.meshes.value"
          :layers="layersShown"
          :toolpath="wb.previewKind.value === 'toolpath' ? wb.toolpath.value : null"
          :toolpath-limit="wb.layerLimit.value"
          :role-visible="wb.roleVisible.value"
          :seam="wb.previewKind.value === 'seam' ? wb.seam.value : null"
          :overhang="wb.previewKind.value === 'overhang' ? wb.overhangFaces.value : null"
          :supports="wb.previewKind.value === 'supports' ? wb.supports.value : []"
          :show-travel="wb.showTravel.value"
        />
        <ToolColumn :on-arrange="wb.arrange" :on-add-plate="wb.addPlate" :on-load="wb.loadModel" />
        <div class="stage-label">{{ t(`app.stage.${wb.stage.value}`) }}</div>
      </div>

      <RightPanel :wb="wb" />
    </div>

    <PlateBar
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

    <PreviewBar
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
      @update:layer-limit="wb.layerLimit.value = $event"
      @update:show-travel="wb.showTravel.value = $event"
      @layers="wb.showLayers"
      @toolpath="wb.showToolpath"
      @seam="wb.showSeam"
      @overhang="wb.showOverhang"
      @supports="wb.showSupports"
      @toggle-role="wb.toggleRole"
      @off="wb.clearPreview"
    />

    <div class="pathbar">
      <input
        v-model="wb.modelPath.value"
        class="path"
        :placeholder="t('path.model')"
        :title="t('path.hint')"
      />
      <button class="btn" :disabled="wb.busy.value" @click="wb.loadModel()">{{ t('action.import') }}</button>
      <input v-model="wb.projectPath.value" class="path" :placeholder="t('path.project')" />
      <button class="btn" :disabled="wb.busy.value" @click="wb.newProject()">{{ t('action.new') }}</button>
      <button class="btn" :disabled="wb.busy.value" @click="wb.openProject()">{{ t('action.open') }}</button>
      <button class="btn" :disabled="wb.busy.value" @click="wb.saveProject()">{{ t('action.save') }}</button>
      <input v-model="wb.outDir.value" class="path" :placeholder="t('path.output')" />
    </div>

    <div class="log">
      <span v-for="line in wb.log.value" :key="line.time + line.text" class="line">
        <i>{{ line.time }}</i> {{ line.text }}
      </span>
      <span v-if="!wb.log.value.length" class="line">{{ t('log.empty') }}</span>
    </div>
  </div>
</template>

<style scoped>
.app {
  display: flex;
  flex-direction: column;
  height: 100vh;
  overflow: hidden;
  background: #16181c;
}

.middle {
  display: flex;
  flex: 1;
  min-height: 0;
}

.canvas {
  position: relative;
  flex: 1;
  min-width: 0;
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

.errorbar {
  display: flex;
  justify-content: space-between;
  gap: 8px;
  padding: 6px 12px;
  font-size: 12px;
  color: #ffd7d7;
  background: #4a1f24;
  border-bottom: 1px solid #6b2a30;
}

.errorbar .close {
  color: inherit;
  background: transparent;
  border: none;
  cursor: pointer;
}

.pathbar {
  display: flex;
  gap: 6px;
  padding: 6px 12px;
  background: #1b1d22;
  border-top: 1px solid #2c2f36;
}

.path {
  flex: 1;
  min-width: 0;
  padding: 4px 8px;
  font-size: 12px;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 5px;
}

.btn {
  padding: 4px 10px;
  font-size: 12px;
  color: var(--fg);
  background: #272b32;
  border: 1px solid #333844;
  border-radius: 5px;
  cursor: pointer;
}

.btn:disabled {
  opacity: 0.5;
  cursor: not-allowed;
}

.log {
  display: flex;
  flex-direction: column-reverse;
  height: 92px;
  overflow-y: auto;
  padding: 6px 12px;
  font-size: 11px;
  color: #8b95a3;
  background: #14161a;
  border-top: 1px solid #2c2f36;
}

.log .line i {
  margin-right: 6px;
  color: #5c6674;
  font-style: normal;
}
</style>
