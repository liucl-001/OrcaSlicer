// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The Printer page (wx TabPrinter): the machines this install knows, with the bed each one has, so a
// printer is chosen by something recognisable instead of by a preset name in a dropdown.
import { computed, ref } from 'vue'
import type { PrinterInfo } from '../lib/slicer'
import { useI18n } from '../composables/i18n'

const { t } = useI18n()

const props = defineProps<{
  printers: PrinterInfo[]
  selected: string
  busy: boolean
}>()

const emit = defineEmits<{
  (e: 'choose', name: string): void
}>()

const query = ref('')

const shown = computed(() => {
  const needle = query.value.trim().toLowerCase()
  if (!needle) return props.printers
  return props.printers.filter((p) => `${p.name}\n${p.model}`.toLowerCase().includes(needle))
})
</script>

<template>
  <section class="printers">
    <input
      class="search"
      :value="query"
      :placeholder="t('printer.search')"
      data-control="printer-search"
      @input="query = ($event.target as HTMLInputElement).value"
    />
    <div class="current">{{ t('printer.current', { name: selected || '—' }) }}</div>

    <div v-if="!printers.length" class="empty">{{ t('printer.empty') }}</div>

    <button
      v-for="printer in shown"
      :key="printer.name"
      class="printer"
      :class="{ active: printer.selected }"
      :data-printer="printer.name"
      :disabled="busy"
      @click="emit('choose', printer.name)"
    >
      <span class="head">
        <span class="name">{{ printer.name }}</span>
        <span class="tag" :class="printer.source">
          {{ printer.source === 'user' ? t('printer.user') : t('printer.system') }}
        </span>
      </span>
      <span class="meta">
        {{ printer.model || t('printer.nomodel') }} ·
        {{
          t('printer.size', {
            width: printer.bed[0].toFixed(0),
            depth: printer.bed[1].toFixed(0),
            height: printer.printable_height.toFixed(0),
          })
        }}
        · {{ t('printer.nozzles', { nozzles: printer.nozzles.map((n) => n.toFixed(2)).join(' / ') || '—' }) }}
      </span>
    </button>
  </section>
</template>

<style scoped>
.printers {
  display: flex;
  flex-direction: column;
  gap: 4px;
}

.search {
  padding: 5px 6px;
  font-size: 11px;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 5px;
}

.current {
  font-size: 10px;
  color: #8b95a3;
  word-break: break-all;
}

.printer {
  display: flex;
  flex-direction: column;
  gap: 2px;
  padding: 5px 7px;
  text-align: left;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 6px;
  cursor: pointer;
}

.printer.active {
  border-color: #4c8bf5;
}

.printer:disabled {
  opacity: 0.6;
  cursor: not-allowed;
}

.head {
  display: flex;
  align-items: center;
  gap: 6px;
}

.name {
  font-size: 11px;
  line-height: 1.3;
}

.tag {
  margin-left: auto;
  padding: 0 4px;
  font-size: 9px;
  color: #8b95a3;
  background: #171a1f;
  border-radius: 5px;
}

.tag.user {
  color: #ffd166;
}

.meta {
  font-size: 10px;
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
</style>
