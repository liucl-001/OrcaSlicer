// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The status bar: the one line at the bottom of the wx window that says whether the program is
// connected, what it is doing, and what it last did.
//
// The log itself is not a permanent band any more — a 92-pixel empty strip under the canvas is
// exactly the dead space this layout was meant to remove. It opens over the workbench when the status
// bar is clicked, and closes again (D-026).
import type { LogLine } from '../composables/workbench'
import { useI18n } from '../composables/i18n'

defineProps<{
  connected: boolean
  busy: boolean
  percent: number
  phase: string
  last: LogLine | null
  open: boolean
}>()

const emit = defineEmits<{ (e: 'toggle-log'): void }>()

const { t } = useI18n()
</script>

<template>
  <footer class="status">
    <span class="dot" :class="{ on: connected }" />
    <span class="state">{{ connected ? t('app.connected') : t('app.disconnected') }}</span>

    <span v-if="busy" class="progress">
      <span class="bar"><span class="fill" :style="{ width: `${Math.max(0, Math.min(100, percent))}%` }" /></span>
      <span class="num">{{ Math.round(percent) }}%</span>
      <span v-if="phase" class="phase">{{ phase }}</span>
    </span>

    <span class="last" :title="last?.text || ''">
      <template v-if="last"><i>{{ last.time }}</i> {{ last.text }}</template>
      <template v-else>{{ t('log.empty') }}</template>
    </span>

    <!-- An icon rather than a word: upstream has no short "Log" msgid, so a word here would fall back
         to English in every language but the two authored ones. The tooltip carries the label. -->
    <button
      class="log"
      :class="{ active: open }"
      data-action="log"
      :title="t('status.log')"
      :aria-label="t('status.log')"
      @click="emit('toggle-log')"
    >
      {{ open ? '⌄' : '⌃' }}
    </button>
  </footer>
</template>

<style scoped>
.status {
  display: flex;
  align-items: center;
  gap: 8px;
  flex: 0 0 26px;
  height: 26px;
  padding: 0 10px;
  font-size: 11px;
  color: #8b95a3;
  background: #1b1d22;
  border-top: 1px solid #2c2f36;
}

.dot {
  width: 7px;
  height: 7px;
  flex: 0 0 7px;
  border-radius: 50%;
  background: #6b7280;
}

.dot.on {
  background: #4ade80;
}

.state {
  flex: 0 0 auto;
}

.progress {
  display: flex;
  align-items: center;
  gap: 6px;
  flex: 0 0 auto;
}

.bar {
  display: block;
  width: 110px;
  height: 5px;
  overflow: hidden;
  background: #22252b;
  border-radius: 3px;
}

.fill {
  display: block;
  height: 100%;
  background: #3b73d9;
}

.num {
  color: var(--fg);
}

.phase {
  max-width: 260px;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.last {
  flex: 1;
  min-width: 0;
  overflow: hidden;
  text-overflow: ellipsis;
  white-space: nowrap;
}

.last i {
  margin-right: 6px;
  color: #5c6674;
  font-style: normal;
}

.log {
  flex: 0 0 auto;
  padding: 2px 8px;
  font-size: 11px;
  color: #8b95a3;
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 4px;
  cursor: pointer;
}

.log.active {
  color: var(--fg);
  border-color: #4c8bf5;
}
</style>
