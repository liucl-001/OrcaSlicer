<!-- Copyright (c) 2026 liucl
     slic3rw is licensed under Mulan PSL v2.
     You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
     See the LICENSE file in src/slic3rw for the full text. -->
<script setup lang="ts">
// The canvas context menu, drawn once for the whole app. Like the notification centre it exists so
// that every place which wants a menu calls this one, instead of each panel inventing its own popup
// with its own wording and its own idea of where it belongs.

import { onBeforeUnmount, onMounted, ref, watch } from 'vue'
import { menuPlacement } from '../lib/menu'
import type { MenuItem } from '../lib/menu'
import { useI18n } from '../composables/i18n'

const props = defineProps<{
  items: MenuItem[]
  /** Cursor position in client coordinates. */
  x: number
  y: number
}>()

const emit = defineEmits<{
  (e: 'pick', id: string): void
  (e: 'close'): void
}>()

const { t } = useI18n()
const box = ref<HTMLDivElement | null>(null)
const placement = ref({ left: 0, top: 0 })

function place() {
  const element = box.value
  if (!element) return
  const rect = element.getBoundingClientRect()
  placement.value = menuPlacement(props.x, props.y, rect.width, rect.height, {
    width: window.innerWidth,
    height: window.innerHeight,
  })
}

watch(() => [props.x, props.y, props.items], place, { flush: 'post', deep: true })

/** Anything outside the menu, or Escape, dismisses it — the wx popup behaves the same way. */
function onPointerDown(event: PointerEvent) {
  if (!box.value?.contains(event.target as Node)) emit('close')
}

function onKey(event: KeyboardEvent) {
  if (event.key === 'Escape') emit('close')
}

onMounted(() => {
  place()
  window.addEventListener('pointerdown', onPointerDown, true)
  window.addEventListener('keydown', onKey)
})

onBeforeUnmount(() => {
  window.removeEventListener('pointerdown', onPointerDown, true)
  window.removeEventListener('keydown', onKey)
})

function label(item: MenuItem): string {
  const text = t(item.key)
  return item.needs ? t('tool.needs', { title: text, method: item.needs }) : text
}
</script>

<template>
  <div
    ref="box"
    class="menu"
    role="menu"
    :style="{ left: `${placement.left}px`, top: `${placement.top}px` }"
    @contextmenu.prevent
  >
    <template v-for="item in items" :key="item.id">
      <div v-if="item.separator" class="sep" />
      <button
        class="item"
        role="menuitem"
        :class="{ danger: item.danger }"
        :disabled="item.disabled"
        :data-menu="item.id"
        :title="label(item)"
        @click="emit('pick', item.id)"
      >
        {{ label(item) }}
      </button>
    </template>
  </div>
</template>

<style scoped>
.menu {
  position: fixed;
  z-index: 40;
  min-width: 148px;
  padding: 4px;
  background: #22252b;
  border: 1px solid #3a3f4a;
  border-radius: 8px;
  box-shadow: 0 10px 26px rgba(0, 0, 0, 0.45);
}

.item {
  display: block;
  width: 100%;
  padding: 6px 10px;
  font-size: 12px;
  text-align: left;
  color: var(--fg);
  background: transparent;
  border: none;
  border-radius: 5px;
  cursor: pointer;
  white-space: nowrap;
}

.item:hover:not(:disabled) {
  background: #2f3540;
}

.item.danger:not(:disabled) {
  color: #f2777a;
}

.item:disabled {
  color: #6f7787;
  cursor: not-allowed;
}

.sep {
  height: 1px;
  margin: 4px 6px;
  background: #343944;
}
</style>
