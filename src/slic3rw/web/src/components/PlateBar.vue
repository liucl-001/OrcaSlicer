// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The plate strip, the wx app's PartPlate list under the canvas: one button per plate with its
// object count, and the same verbs the list offers — add, copy, rename, delete, switch.
import { ref } from 'vue'
import type { PlateInfo } from '../lib/slicer'
import { useI18n } from '../composables/i18n'

const { t } = useI18n()

const props = defineProps<{
  plates: PlateInfo[]
  busy: boolean
  name: string
  /** `column` stacks the strip for the left rail; the default is the row under the canvas. */
  column?: boolean
}>()

const emit = defineEmits<{
  (e: 'add'): void
  (e: 'select', plate: number): void
  (e: 'duplicate', plate: number): void
  (e: 'remove', plate: number): void
  (e: 'rename', plate: number, name: string): void
  (e: 'update:name', value: string): void
}>()

/** The plate a rename applies to: the one the user last clicked, so a rename never has to guess. */
const target = ref<number | null>(null)

function pick(plate: number) {
  target.value = plate
  emit('select', plate)
}

function commitRename() {
  if (target.value === null) return
  emit('rename', target.value, props.name)
}
</script>

<template>
  <div class="strip" :class="{ column }">
    <div class="plates">
      <button
        v-for="plate in plates"
        :key="plate.plate"
        class="plate"
        :class="{ active: plate.current, target: target === plate.plate }"
        :data-plate="plate.plate"
        @click="pick(plate.plate)"
      >
        <span class="index">{{ t('plate.index', { plate: plate.plate }) }}</span>
        <span class="count">{{ plate.objects }}</span>
      </button>
      <button class="tool" :disabled="busy" data-plate-action="add" :title="t('plate.add')" @click="emit('add')">
        ＋
      </button>
    </div>

    <div class="actions">
      <button
        class="tool"
        :disabled="busy || target === null"
        data-plate-action="duplicate"
        :title="t('plate.duplicate')"
        @click="target !== null && emit('duplicate', target)"
      >
        {{ t('plate.duplicate') }}
      </button>
      <button
        class="tool"
        :disabled="busy || target === null || plates.length <= 1"
        data-plate-action="remove"
        :title="plates.length <= 1 ? t('plate.last') : t('plate.remove')"
        @click="target !== null && emit('remove', target)"
      >
        {{ t('plate.remove') }}
      </button>
      <input
        class="name"
        :value="name"
        :disabled="busy || target === null"
        :placeholder="t('plate.name')"
        data-plate-action="name"
        @input="emit('update:name', ($event.target as HTMLInputElement).value)"
        @keyup.enter="commitRename"
      />
      <button class="tool" :disabled="busy || target === null" data-plate-action="rename" @click="commitRename">
        {{ t('plate.rename') }}
      </button>
    </div>
  </div>
</template>

<style scoped>
.strip {
  display: flex;
  align-items: center;
  gap: 12px;
  padding: 6px 10px;
  background: #1b1d22;
  border-top: 1px solid #2c2f36;
}

/* In the left rail the strip is a block: plates wrap, the verbs sit under them, the name field takes
   the row. Same component, same handlers — only the direction changes. */
.strip.column {
  flex-direction: column;
  align-items: stretch;
  gap: 6px;
  padding: 0;
  background: transparent;
  border-top: none;
}

.strip.column .plates {
  flex-wrap: wrap;
}

.strip.column .actions {
  flex-wrap: wrap;
  margin-left: 0;
}

.strip.column .name {
  flex: 1;
  min-width: 0;
}

.plates {
  display: flex;
  align-items: center;
  gap: 4px;
}

.plate {
  display: flex;
  align-items: center;
  gap: 6px;
  padding: 4px 8px;
  font-size: 11px;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 5px;
  cursor: pointer;
}

.plate.active {
  border-color: #4c8bf5;
  color: #fff;
}

.plate.target {
  background: #262b34;
}

.plate .count {
  padding: 0 4px;
  font-size: 10px;
  color: #8b95a3;
  background: #171a1f;
  border-radius: 6px;
}

.actions {
  display: flex;
  align-items: center;
  gap: 4px;
  margin-left: auto;
}

.tool {
  padding: 4px 8px;
  font-size: 11px;
  color: var(--fg);
  background: #272b32;
  border: 1px solid #333844;
  border-radius: 5px;
  cursor: pointer;
}

.tool:disabled {
  opacity: 0.45;
  cursor: not-allowed;
}

.name {
  width: 120px;
  padding: 4px 6px;
  font-size: 11px;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 5px;
}
</style>
