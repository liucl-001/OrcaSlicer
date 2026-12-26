// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<!--
  The plugin panel, rebuilt as a web page. It renders the same description the native tab builder
  consumes ({title, controls[]}), so one plugin definition can be shown either way while both paths
  exist — and this is the cheapest possible first target: no 3D, no swyx, just the bridge.
-->
<script setup lang="ts">
import { onMounted, onUnmounted, ref } from 'vue'
import { call, emit, on } from '../bridge'

interface Control {
  id: string
  type: 'label' | 'button' | 'text' | 'check'
  text?: string
  checked?: boolean
}

interface TabDescription {
  tab: number
  title: string
  controls: Control[]
}

const tab = ref<TabDescription | null>(null)
const values = ref<Record<string, string>>({})
const checked = ref<Record<string, boolean>>({})
const log = ref<string[]>([])

function note(line: string) {
  log.value = [line, ...log.value].slice(0, 6)
}

let off: (() => void) | null = null

onMounted(async () => {
  tab.value = await call<TabDescription>('plugin.tab.describe', { tab: 1 })
  for (const c of tab.value.controls) {
    if (c.type === 'text')
      values.value[c.id] = c.text ?? ''
    if (c.type === 'check')
      checked.value[c.id] = c.checked ?? false
  }

  // Two things arrive on the same channel and must be told apart by topic, not by guessing:
  // a control the plugin changed under us, and a state push from the host.
  off = on('ui.control.set_value', (payload) => {
    const p = payload as { id?: string; value?: string }
    if (!p?.id)
      return
    values.value[p.id] = p.value ?? ''
    note(`plugin set ${p.id} = ${p.value ?? ''}`)
  })
})

onUnmounted(() => off?.())

function click(id: string) {
  emit('ui.control', { tab: tab.value?.tab ?? 0, id, event: 'click', value: '' })
  note(`click ${id}`)
}

function change(id: string, value: string) {
  emit('ui.control', { tab: tab.value?.tab ?? 0, id, event: 'change', value })
  note(`change ${id} = ${value}`)
}

async function run() {
  try {
    await call('command.ui.notify', { level: 'info', message: 'web panel: run clicked' })
    note('notify ok')
  } catch (e) {
    note(`notify failed: ${(e as { message?: string }).message ?? String(e)}`)
  }
}
</script>

<template>
  <section v-if="tab" class="panel">
    <h1>{{ tab.title }}</h1>

    <div v-for="c in tab.controls" :key="c.id" class="row">
      <template v-if="c.type === 'label'">
        <span class="label">{{ c.id }}</span>
        <span class="value">{{ values[c.id] ?? c.text ?? '' }}</span>
      </template>

      <template v-else-if="c.type === 'button'">
        <button class="btn" @click="click(c.id)">{{ c.text ?? c.id }}</button>
      </template>

      <template v-else-if="c.type === 'text'">
        <span class="label">{{ c.id }}</span>
        <input
          class="input"
          :value="values[c.id]"
          @input="change(c.id, ($event.target as HTMLInputElement).value)"
        />
      </template>

      <template v-else-if="c.type === 'check'">
        <label class="check">
          <input
            type="checkbox"
            :checked="checked[c.id]"
            @change="change(c.id, String(($event.target as HTMLInputElement).checked))"
          />
          {{ c.text ?? c.id }}
        </label>
      </template>
    </div>

    <div class="row">
      <button class="btn primary" @click="run">Run via capability</button>
    </div>

    <ul v-if="log.length" class="log">
      <li v-for="(line, i) in log" :key="i">{{ line }}</li>
    </ul>
  </section>
</template>
