// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The top bar of the wx app (src/slic3r/GUI/MainFrame.cpp:465): the page tabs on the left, the three
// preset combos and the slice buttons on the right. Undo/redo live here too, so they are shown and
// disabled rather than dropped — the gap is part of the parity table.

import type { PresetItem, PresetLists } from '../lib/slicer'
import type { Stage } from '../composables/workbench'

defineProps<{
  stage: Stage
  connected: boolean
  busy: boolean
  presets: PresetLists | null
  printer: string
  process: string
  filament: string
}>()

const emit = defineEmits<{
  (e: 'update:stage', value: Stage): void
  (e: 'update:printer', value: string): void
  (e: 'update:process', value: string): void
  (e: 'update:filament', value: string): void
  (e: 'apply-presets'): void
  (e: 'slice'): void
  (e: 'cancel'): void
}>()

function names(items: PresetItem[] | undefined): PresetItem[] {
  return items ?? []
}
</script>

<template>
  <header class="topbar">
    <div class="tabs">
      <button
        v-for="tab in (['prepare', 'preview'] as Stage[])"
        :key="tab"
        class="tab"
        :class="{ active: stage === tab }"
        :data-tab="tab"
        @click="emit('update:stage', tab)"
      >
        {{ tab === 'prepare' ? '准备' : '预览' }}
      </button>
      <span class="dot" :class="{ on: connected }" :title="connected ? '服务已连接' : '服务未连接'" />
    </div>

    <div class="presets">
      <select
        :value="printer"
        class="combo"
        title="打印机"
        @change="emit('update:printer', ($event.target as HTMLSelectElement).value); emit('apply-presets')"
      >
        <option v-for="item in names(presets?.printer)" :key="item.name" :value="item.name">
          {{ item.name }}
        </option>
      </select>
      <select
        :value="process"
        class="combo"
        title="工艺"
        @change="emit('update:process', ($event.target as HTMLSelectElement).value); emit('apply-presets')"
      >
        <option v-for="item in names(presets?.process)" :key="item.name" :value="item.name">
          {{ item.name }}
        </option>
      </select>
      <select
        :value="filament"
        class="combo"
        title="材料"
        @change="emit('update:filament', ($event.target as HTMLSelectElement).value); emit('apply-presets')"
      >
        <option v-for="item in names(presets?.filament)" :key="item.name" :value="item.name">
          {{ item.name }}
        </option>
      </select>
    </div>

    <div class="actions">
      <button class="ghost" disabled title="撤销（待服务端接口 history.undo）">↶</button>
      <button class="ghost" disabled title="重做（待服务端接口 history.redo）">↷</button>
      <button class="primary" :disabled="busy || !connected" data-action="slice" @click="emit('slice')">
        {{ busy ? '切片中…' : '切片' }}
      </button>
      <button v-if="busy" class="ghost" data-action="cancel" @click="emit('cancel')">取消</button>
    </div>
  </header>
</template>

<style scoped>
.topbar {
  display: flex;
  align-items: center;
  gap: 12px;
  padding: 0 12px;
  height: 44px;
  background: #1b1d22;
  border-bottom: 1px solid #2c2f36;
}

.tabs {
  display: flex;
  align-items: center;
  gap: 4px;
}

.tab {
  padding: 6px 14px;
  font-size: 13px;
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

.dot {
  width: 8px;
  height: 8px;
  margin-left: 6px;
  border-radius: 50%;
  background: #6b7280;
}

.dot.on {
  background: #4ade80;
}

.presets {
  display: flex;
  gap: 6px;
  flex: 1;
  min-width: 0;
}

.combo {
  min-width: 0;
  max-width: 320px;
  padding: 5px 8px;
  font-size: 12px;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 6px;
}

.actions {
  display: flex;
  gap: 6px;
}

.ghost,
.primary {
  padding: 5px 12px;
  font-size: 12px;
  border-radius: 6px;
  cursor: pointer;
}

.ghost {
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
}

.primary {
  color: #fff;
  background: #3b73d9;
  border: 1px solid #3b73d9;
}

.primary:disabled {
  opacity: 0.6;
  cursor: not-allowed;
}
</style>
