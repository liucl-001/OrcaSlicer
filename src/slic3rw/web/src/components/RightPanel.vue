// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The parameter panel of the wx app (src/slic3r/GUI/Tab.cpp: TabCtrl over TabPrint / TabPrintObject /
// TabPrintLayer / TabFilament / TabPrinter), with the same five pages in the same order.
//
// Global, Filament and Printer are settings trees driven by the option metadata in PrintConfig.cpp.
// Rendering them needs the service to publish that metadata (`preset.schema`), so for now those three
// pages state what is missing instead of showing a hand-written subset — a hand-written subset would
// drift from the real option set and lie about what the program can do.
//
// The transform block stands in for the canvas gizmos (GLGizmoMove/Rotate/Scale). The values go
// through object.transform, which is the same path the gizmos end up in.

import type { DocumentState, PlateInfo } from '../lib/slicer'
import type { ParamPage } from '../composables/workbench'

defineProps<{
  page: ParamPage
  state: DocumentState | null
  plates: PlateInfo[]
  selected: number | null
  move: { x: number; y: number; z: number }
  rotateDeg: number
  scaleFactor: number
  busy: boolean
}>()

const emit = defineEmits<{
  (e: 'update:page', value: ParamPage): void
  (e: 'update:move', value: { x: number; y: number; z: number }): void
  (e: 'update:rotateDeg', value: number): void
  (e: 'update:scaleFactor', value: number): void
  (e: 'select', id: number): void
  (e: 'remove', id: number): void
  (e: 'duplicate'): void
  (e: 'apply-move'): void
  (e: 'apply-rotate'): void
  (e: 'apply-scale'): void
}>()

const pages: { id: ParamPage; title: string }[] = [
  { id: 'global', title: '全局' },
  { id: 'objects', title: '对象' },
  { id: 'layer', title: '层' },
  { id: 'filament', title: '材料' },
  { id: 'printer', title: '打印机' },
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
        :class="{ active: page === item.id }"
        :data-page="item.id"
        @click="emit('update:page', item.id)"
      >
        {{ item.title }}
      </button>
    </nav>

    <!-- Objects: the list, plus the transform values the gizmos would drive. -->
    <section v-if="page === 'objects'" class="body">
      <div class="objects">
        <div v-if="!state?.objects.length" class="empty">还没有对象</div>
        <button
          v-for="object in state?.objects"
          :key="object.id"
          class="object"
          :class="{ active: selected === object.id }"
          :data-object="object.id"
          @click="emit('select', object.id)"
        >
          <span class="name">{{ object.name }}</span>
          <span class="meta">{{ object.volumes }} 体 / {{ object.instances }} 实例</span>
          <span class="meta">{{ box(object.bbox) }} mm</span>
          <span class="remove" title="移除" @click.stop="emit('remove', object.id)">✕</span>
        </button>
      </div>

      <div class="section-title">变换<span class="hint">（原版为画布 gizmo，这里先用数值）</span></div>
      <div class="grid-3">
        <input
          class="num"
          type="number"
          :value="move.x"
          title="X"
          @input="emit('update:move', { ...move, x: Number(($event.target as HTMLInputElement).value) })"
        />
        <input
          class="num"
          type="number"
          :value="move.y"
          title="Y"
          @input="emit('update:move', { ...move, y: Number(($event.target as HTMLInputElement).value) })"
        />
        <input
          class="num"
          type="number"
          :value="move.z"
          title="Z"
          @input="emit('update:move', { ...move, z: Number(($event.target as HTMLInputElement).value) })"
        />
      </div>
      <div class="row">
        <button class="btn" :disabled="busy || selected === null" @click="emit('apply-move')">移动</button>
        <span class="unit">mm</span>
      </div>

      <div class="grid-2">
        <input
          class="num"
          type="number"
          :value="rotateDeg"
          title="绕 Z 旋转度数"
          @input="emit('update:rotateDeg', Number(($event.target as HTMLInputElement).value))"
        />
        <button class="btn" :disabled="busy || selected === null" @click="emit('apply-rotate')">旋转 °</button>
      </div>

      <div class="grid-2">
        <input
          class="num"
          type="number"
          step="0.1"
          :value="scaleFactor"
          title="缩放比例"
          @input="emit('update:scaleFactor', Number(($event.target as HTMLInputElement).value))"
        />
        <button class="btn" :disabled="busy || selected === null" @click="emit('apply-scale')">缩放 ×</button>
      </div>

      <div class="row">
        <button class="btn" :disabled="busy || selected === null" @click="emit('duplicate')">复制一份</button>
      </div>

      <div class="section-title">盘</div>
      <div class="plates">
        <button
          v-for="plate in plates"
          :key="plate.plate"
          class="plate"
          :class="{ active: plate.current }"
          :data-plate="plate.plate"
        >
          盘 {{ plate.plate }}<span class="count">{{ plate.objects }}</span>
        </button>
      </div>

      <div class="section-title">缺的接口</div>
      <ul class="todo">
        <li>逐对象参数：需 <code>config.get</code> / <code>config.set</code></li>
        <li>摆放面 / 切割 / 简化 / 中空：需对应 <code>object.*</code></li>
        <li>支撑、接缝、多色绘制：需 <code>object.set_face_paint</code></li>
      </ul>
    </section>

    <!-- Global / Filament / Printer are the same kind of page: an option tree. -->
    <section v-else-if="page === 'global' || page === 'filament' || page === 'printer'" class="body">
      <div class="empty big">
        <p>这里要放原版那一整套设置树（Global → 工艺 + 材料 + 打印机，逐项带 tooltip、单位、上下限）。</p>
        <p>手工挑十几项抄上来会跟 <code>PrintConfig.cpp</code> 里的真实选项集脱节，所以先不画。</p>
        <p>它等的接口是 <code>preset.schema</code>（选项元数据）+ <code>config.get</code> / <code>config.set</code>。</p>
      </div>
      <div v-if="page === 'global'" class="section-title">当前预设</div>
      <dl v-if="page === 'global'" class="kv">
        <dt>打印机</dt>
        <dd>{{ state?.presets.printer ?? '—' }}</dd>
        <dt>工艺</dt>
        <dd>{{ state?.presets.process ?? '—' }}</dd>
        <dt>材料</dt>
        <dd>{{ state?.presets.filaments.join(' / ') || '—' }}</dd>
      </dl>
    </section>

    <section v-else class="body">
      <div class="empty big">
        <p>层页放逐层参数：层高范围、逐层速度/流量覆盖，靠可变层高（工具条「层高」）与 <code>layer.edit</code>。</p>
      </div>
    </section>
  </aside>
</template>

<style scoped>
.panel {
  display: flex;
  flex-direction: column;
  min-width: 300px;
  max-width: 340px;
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
  margin: 0;
  font-size: 12px;
}

.kv dt {
  color: #8b95a3;
}

.kv dd {
  margin: 0;
  word-break: break-all;
}
</style>
