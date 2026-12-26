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
import { LOCALES } from '../lib/i18n'
import type { Locale } from '../lib/i18n'
import { useI18n } from '../composables/i18n'

const { locale, t, setLocale } = useI18n()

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
    <!-- The File menu sits left of the tabs, where a menu bar would be. -->
    <slot name="menu" />
    <div class="tabs">
      <button
        v-for="tab in (['prepare', 'preview', 'device'] as Stage[])"
        :key="tab"
        class="tab"
        :class="{ active: stage === tab }"
        :data-tab="tab"
        @click="emit('update:stage', tab)"
      >
        {{ t(`app.stage.${tab}`) }}
      </button>
      <span
        class="dot"
        :class="{ on: connected }"
        :title="connected ? t('app.connected') : t('app.disconnected')"
      />
    </div>

    <div class="presets">
      <select
        :value="printer"
        class="combo"
        :title="t('kv.printer')"
        @change="emit('update:printer', ($event.target as HTMLSelectElement).value); emit('apply-presets')"
      >
        <option v-for="item in names(presets?.printer)" :key="item.name" :value="item.name">
          {{ item.name }}
        </option>
      </select>
      <select
        :value="process"
        class="combo"
        :title="t('kv.process')"
        @change="emit('update:process', ($event.target as HTMLSelectElement).value); emit('apply-presets')"
      >
        <option v-for="item in names(presets?.process)" :key="item.name" :value="item.name">
          {{ item.name }}
        </option>
      </select>
      <select
        :value="filament"
        class="combo"
        :title="t('kv.filament')"
        @change="emit('update:filament', ($event.target as HTMLSelectElement).value); emit('apply-presets')"
      >
        <option v-for="item in names(presets?.filament)" :key="item.name" :value="item.name">
          {{ item.name }}
        </option>
      </select>
    </div>

    <div class="actions">
      <!-- The wx app switches language under Preferences; a top-bar combo is the one place this shell
           can offer it without a preferences dialog of its own. -->
      <select
        class="combo lang"
        :value="locale"
        :title="t('app.language')"
        data-control="locale"
        @change="setLocale(($event.target as HTMLSelectElement).value as Locale)"
      >
        <option v-for="item in LOCALES" :key="item.id" :value="item.id">{{ item.label }}</option>
      </select>
      <button class="ghost icon" disabled :title="t('topbar.undo')" :aria-label="t('topbar.undo')" data-action="undo">
        <svg viewBox="0 0 16 16" aria-hidden="true"><path d="M3.4 6.4h6.2a3.6 3.6 0 0 1 0 7.2H7.2" /><path d="M6.2 3.2L3 6.4l3.2 3.2" /></svg>
      </button>
      <button class="ghost icon" disabled :title="t('topbar.redo')" :aria-label="t('topbar.redo')" data-action="redo">
        <svg viewBox="0 0 16 16" aria-hidden="true"><path d="M12.6 6.4H6.4a3.6 3.6 0 0 0 0 7.2h2.4" /><path d="M9.8 3.2L13 6.4l-3.2 3.2" /></svg>
      </button>
      <button class="primary" :disabled="busy || !connected" data-action="slice" @click="emit('slice')">
        {{ busy ? t('topbar.slicing') : t('topbar.slice') }}
      </button>
      <button v-if="busy" class="ghost" data-action="cancel" @click="emit('cancel')">
        {{ t('common.cancel') }}
      </button>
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

.lang {
  max-width: 92px;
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

/* An icon-only button keeps the square footprint of the wx tool so the two bars read the same
   width; the name lives in title and aria-label instead of two glyphs of text. */
.icon {
  display: grid;
  place-items: center;
  width: 32px;
  height: 26px;
  padding: 0;
}

.icon svg {
  width: 16px;
  height: 16px;
  fill: none;
  stroke: currentColor;
  stroke-width: 1.4;
  stroke-linecap: round;
  stroke-linejoin: round;
}

.icon:disabled {
  color: #5b6270;
  cursor: not-allowed;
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
