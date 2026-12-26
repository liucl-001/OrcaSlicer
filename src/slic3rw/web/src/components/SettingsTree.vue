// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The settings tree of the wx app: a page per preset kind, its categories in definition order, one
// row per option with the label, unit text and tooltip the definitions carry. The rows are not a
// hand-picked subset — they are whatever ConfigOptionDef publishes, so the page cannot claim a
// setting the program does not have or hide one it does.
import { computed, ref, watch } from 'vue'
import type { PresetOption, PresetSchema, SettingsKind } from '../lib/slicer'
import { fieldKind, filterOptions, formatValue, groupOptions, parseValue } from '../lib/settings'
import { useI18n } from '../composables/i18n'

const { locale, t, td, ensureDictionary } = useI18n()

// Option labels, tooltips and category names are English msgids sent by the service; the dictionary
// for the current language turns them into the words the wx tabs use. It is a separate chunk because
// it is much larger than the frame text, so it is fetched when a settings page is open — and fetched
// again whenever the language changes, since each language has its own.
watch(locale, (id) => void ensureDictionary(id), { immediate: true })

const props = defineProps<{
  schema: PresetSchema | null
  kind: SettingsKind
  query: string
  values: Record<string, unknown>
  busy: boolean
  dirty: Set<string>
}>()

const emit = defineEmits<{
  (e: 'switch', kind: SettingsKind): void
  (e: 'update:query', value: string): void
  (e: 'set', key: string, value: string | number | boolean): void
  (e: 'save'): void
  (e: 'discard'): void
}>()

/** How many of the edits in the shadow belong to this page. The service counts them per preset kind,
 *  so a filament page does not report the machine's unsaved keys. */
const dirtyCount = computed(() => props.dirty.size)

const kinds: { id: SettingsKind; key: string }[] = [
  { id: 'process', key: 'settings.kind.process' },
  { id: 'filament', key: 'settings.kind.filament' },
  { id: 'printer', key: 'settings.kind.printer' },
]

const edited = ref<Record<string, string>>({})
const open = ref<Record<string, boolean>>({})

/** The rows as the page shows them: service text translated, then searched, then grouped. */
const groups = computed(() => {
  const rows = (props.schema?.options ?? []).map((option) => ({
    ...option,
    label: td(option.label),
    tooltip: td(option.tooltip),
    category: td(option.category),
    sidetext: option.sidetext ? td(option.sidetext) : option.sidetext,
    enum_labels: option.enum_labels?.map((label) => td(label)),
  }))
  return groupOptions(filterOptions(rows, props.query), t('settings.other'))
})

// A local edit belongs to the page it was typed on, so switching kind starts from the config again
// rather than carrying another preset's strings into these rows.
watch(
  () => props.kind,
  () => {
    edited.value = {}
    open.value = {}
  },
)

/** What the row shows: the local edit if there is one, otherwise the value in the config. A local
 *  edit is kept after the write so the row does not jump back to a stale value while the round trip
 *  is still in flight. */
function shown(option: PresetOption): string {
  return edited.value[option.key] ?? formatValue(props.values[option.key] ?? option.default ?? '')
}

function dirty(option: PresetOption): boolean {
  // Either typed here and not yet acknowledged, or accepted by the service and not saved yet — the
  // second case is what makes the mark survive a page reload.
  return edited.value[option.key] !== undefined || props.dirty.has(option.key)
}

function edit(option: PresetOption, raw: string) {
  edited.value = { ...edited.value, [option.key]: raw }
  const value = parseValue(option, raw)
  if (value === undefined) return
  emit('set', option.key, value)
}

function toggleBool(option: PresetOption, on: boolean) {
  edited.value = { ...edited.value, [option.key]: on ? '1' : '0' }
  emit('set', option.key, on)
}

function isOn(option: PresetOption): boolean {
  return shown(option) === '1'
}

function openCategory(category: string): boolean {
  return open.value[category] ?? true
}

function toggleCategory(category: string) {
  open.value = { ...open.value, [category]: !openCategory(category) }
}
</script>

<template>
  <section class="settings">
    <div class="head">
      <div class="kinds">
        <button
          v-for="item in kinds"
          :key="item.id"
          class="kind"
          :class="{ active: kind === item.id }"
          :data-settings="item.id"
          @click="emit('switch', item.id)"
        >
          {{ t(item.key) }}
        </button>
      </div>
      <input
        class="search"
        :value="query"
        :placeholder="t('settings.search')"
        data-control="settings-search"
        @input="emit('update:query', ($event.target as HTMLInputElement).value)"
      />
      <span class="count">{{ t('settings.count', { count: schema?.count ?? 0 }) }}</span>
      <!-- The shadow: what was changed and not saved yet, and the two buttons the wx panel has for it.
           Nothing here writes a preset file; the service keeps the changes alive across preset switches
           and slices from them, and 「保存预设」 is the moment they become the preset. -->
      <div v-if="dirtyCount" class="shadow">
        <span class="dirty-count">{{ t('settings.dirty', { count: dirtyCount }) }}</span>
        <button class="shadow-action" data-action="save-preset" :disabled="busy" @click="emit('save')">
          {{ t('settings.save') }}
        </button>
        <button class="shadow-action" data-action="discard-preset" :disabled="busy" @click="emit('discard')">
          {{ t('settings.discard') }}
        </button>
      </div>
    </div>

    <div v-if="!schema" class="empty">{{ t('settings.empty') }}</div>
    <div v-else-if="!groups.length" class="empty">{{ t('settings.noMatch') }}</div>

    <div v-for="group in groups" :key="group.category" class="group">
      <button class="category" :data-category="group.category" @click="toggleCategory(group.category)">
        <span class="caret">{{ openCategory(group.category) ? '▾' : '▸' }}</span>
        {{ group.category }}
        <span class="size">{{ group.options.length }}</span>
      </button>

      <div v-show="openCategory(group.category)" class="rows">
        <div
          v-for="option in group.options"
          :key="option.key"
          class="row"
          :class="{ dirty: dirty(option), readonly: option.readonly }"
          :data-option="option.key"
          :title="option.tooltip"
        >
          <label class="label">
            {{ option.label }}
            <span v-if="option.sidetext" class="side">{{ option.sidetext }}</span>
          </label>

          <template v-if="fieldKind(option) === 'bool'">
            <input
              type="checkbox"
              :checked="isOn(option)"
              :disabled="option.readonly"
              @change="toggleBool(option, ($event.target as HTMLInputElement).checked)"
            />
          </template>
          <template v-else-if="fieldKind(option) === 'enum'">
            <select
              :value="shown(option)"
              :disabled="option.readonly"
              @change="edit(option, ($event.target as HTMLSelectElement).value)"
            >
              <option v-for="(value, index) in option.enum_values" :key="value" :value="value">
                {{ option.enum_labels?.[index] ?? value }}
              </option>
            </select>
          </template>
          <template v-else-if="fieldKind(option) === 'unsupported'">
            <span class="na" :title="t('settings.unsupported', { type: option.type })">
              {{ t('settings.unsupported', { type: option.type }) }}
            </span>
          </template>
          <template v-else>
            <input
              class="field"
              :type="fieldKind(option) === 'number' ? 'number' : 'text'"
              :step="option.type === 'int' ? 1 : 'any'"
              :min="option.min || undefined"
              :max="option.max || undefined"
              :value="shown(option)"
              :disabled="option.readonly"
              @change="edit(option, ($event.target as HTMLInputElement).value)"
            />
          </template>
        </div>
      </div>
    </div>
  </section>
</template>

<style scoped>
.settings {
  display: flex;
  flex-direction: column;
  gap: 6px;
}

.head {
  display: grid;
  grid-template-columns: 1fr auto;
  gap: 6px;
  position: sticky;
  top: -10px;
  padding: 6px 0;
  background: #1b1d22;
  z-index: 1;
}

.kinds {
  display: flex;
  gap: 4px;
}

.kind {
  flex: 1;
  padding: 4px 6px;
  font-size: 11px;
  color: #9aa3b0;
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 5px;
  cursor: pointer;
}

.kind.active {
  color: #fff;
  border-color: #4c8bf5;
}

.search {
  grid-column: 1 / span 2;
  padding: 5px 6px;
  font-size: 11px;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 5px;
}

.count {
  font-size: 10px;
  color: #8b95a3;
  align-self: center;
}

.group {
  margin-bottom: 4px;
}

.category {
  display: flex;
  align-items: center;
  gap: 6px;
  width: 100%;
  padding: 5px 6px;
  font-size: 11px;
  letter-spacing: 0.06em;
  text-transform: uppercase;
  color: #8b95a3;
  background: #1e2127;
  border: none;
  border-radius: 5px;
  cursor: pointer;
}

.category .size {
  margin-left: auto;
  color: #5f6875;
}

.rows {
  display: flex;
  flex-direction: column;
  gap: 3px;
  margin-top: 3px;
}

.row {
  display: grid;
  grid-template-columns: 1fr 96px;
  align-items: center;
  gap: 6px;
  padding: 3px 6px;
  border-radius: 5px;
}

.row:hover {
  background: #20242b;
}

.row.dirty .label {
  color: #ffd166;
}

.row.readonly .label {
  color: #6b7280;
}

.label {
  font-size: 11px;
  line-height: 1.35;
  word-break: break-word;
}

.side {
  margin-left: 4px;
  color: #8b95a3;
}

.field,
select {
  width: 100%;
  padding: 3px 5px;
  font-size: 11px;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 4px;
}

.row input[type='checkbox'] {
  justify-self: start;
}

.na {
  font-size: 10px;
  color: #6b7280;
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
