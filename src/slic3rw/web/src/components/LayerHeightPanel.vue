// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// Variable layer height, in the one place the wx app puts it: a mode that edits one object's layer
// heights. The wx canvas draws a bar over the object and you drag it; the numbers it writes are
// layer-height ranges on the object, so a range is what this panel edits. Same data, so a range set
// here slices exactly like one set by hand there.

import { ref, watch } from 'vue'
import { useI18n } from '../composables/i18n'

const props = defineProps<{
  ranges: { from: number; to: number; height: number }[]
  onApply: (from: number, to: number, height: number) => void
  onClear: () => void
  onClose: () => void
}>()

const { t } = useI18n()

const from = ref('')
const to = ref('')
const height = ref('')

/** Opening the panel starts from the object as it is, not from whatever the last object needed. */
watch(
  () => props.ranges.length,
  () => {
    if (props.ranges.length > 0 && height.value === '') height.value = '0.12'
  },
)

function apply() {
  const f = Number(from.value)
  const s = Number(to.value)
  const h = Number(height.value)
  if (!Number.isFinite(f) || !Number.isFinite(s) || !Number.isFinite(h)) return
  props.onApply(f, s, h)
}
</script>

<template>
  <div class="layerheight" role="dialog" :aria-label="t('layerheight.title')">
    <header>
      <span>{{ t('layerheight.title') }}</span>
      <button class="close" :aria-label="t('common.cancel')" @click="onClose">×</button>
    </header>
    <p class="hint">{{ t('layerheight.hint') }}</p>

    <ul v-if="ranges.length" class="ranges">
      <li v-for="range in ranges" :key="`${range.from}-${range.to}`">
        <span class="span">{{ range.from.toFixed(2) }} – {{ range.to.toFixed(2) }} mm</span>
        <span class="value">{{ range.height.toFixed(3) }} mm</span>
      </li>
    </ul>
    <p v-else class="empty">{{ t('layerheight.none') }}</p>

    <div class="fields">
      <label>
        <span>{{ t('layerheight.from') }}</span>
        <input v-model="from" type="number" step="0.1" min="0" />
      </label>
      <label>
        <span>{{ t('layerheight.to') }}</span>
        <input v-model="to" type="number" step="0.1" min="0" />
      </label>
      <label>
        <span>{{ t('layerheight.height') }}</span>
        <input v-model="height" type="number" step="0.01" min="0.01" />
      </label>
    </div>

    <div class="actions">
      <button class="primary" @click="apply">{{ t('layerheight.apply') }}</button>
      <button @click="onClear">{{ t('layerheight.clear') }}</button>
    </div>
  </div>
</template>

<style scoped>
.layerheight {
  position: absolute;
  left: 56px;
  top: 12px;
  width: 268px;
  padding: 10px 12px 12px;
  background: var(--panel, #26282c);
  color: var(--text, #e8e8e8);
  border: 1px solid var(--line, #3a3d42);
  border-radius: 8px;
  box-shadow: 0 8px 24px rgb(0 0 0 / 45%);
  font-size: 12px;
  z-index: 6;
}

header {
  display: flex;
  align-items: center;
  justify-content: space-between;
  font-weight: 600;
  margin-bottom: 6px;
}

.close {
  background: none;
  border: none;
  color: inherit;
  font-size: 16px;
  line-height: 1;
  cursor: pointer;
}

.hint {
  margin: 0 0 8px;
  color: var(--muted, #9aa0a6);
  line-height: 1.45;
}

.ranges {
  margin: 0 0 8px;
  padding: 0;
  list-style: none;
  max-height: 120px;
  overflow: auto;
}

.ranges li {
  display: flex;
  justify-content: space-between;
  padding: 3px 0;
  border-bottom: 1px solid var(--line, #3a3d42);
}

.ranges .value {
  color: var(--accent, #f0a23c);
}

.empty {
  margin: 0 0 8px;
  color: var(--muted, #9aa0a6);
}

.fields {
  display: grid;
  grid-template-columns: 1fr;
  gap: 6px;
}

.fields label {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
}

.fields input {
  width: 96px;
  padding: 3px 6px;
  background: var(--input, #1d1f22);
  color: inherit;
  border: 1px solid var(--line, #3a3d42);
  border-radius: 4px;
}

.actions {
  display: flex;
  gap: 8px;
  margin-top: 10px;
}

.actions button {
  flex: 1;
  padding: 5px 8px;
  background: var(--input, #1d1f22);
  color: inherit;
  border: 1px solid var(--line, #3a3d42);
  border-radius: 4px;
  cursor: pointer;
}

.actions .primary {
  background: var(--accent, #f0a23c);
  border-color: var(--accent, #f0a23c);
  color: #1d1f22;
  font-weight: 600;
}
</style>
