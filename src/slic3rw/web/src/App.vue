<!-- Copyright (c) 2026 liucl
     slic3rw is licensed under Mulan PSL v2.
     You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
     See the LICENSE file in src/slic3rw for the full text. -->
<script setup lang="ts">
// The workbench. Everything it shows comes from the slicing service over JSON-RPC; it holds no model
// of its own, so what it draws and what gets printed cannot drift apart.
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'
import Viewport from './components/Viewport.vue'
import {
  SlicerClient,
  type BedInfo,
  type DocumentState,
  type JobStatus,
  type LayerPreview,
  type MeshInfo,
  type PresetLists,
  type Json,
} from './lib/slicer'

const client = new SlicerClient()

const connected = ref(false)
const busy = ref(false)
const error = ref('')
const status = ref('')

const state = ref<DocumentState | null>(null)
const bed = ref<BedInfo | null>(null)
const meshes = ref<MeshInfo[]>([])
const presets = ref<PresetLists | null>(null)

const printer = ref('')
const process = ref('')
const filament = ref('')

const job = ref<JobStatus | null>(null)
const percent = ref(0)
const phase = ref('')
const gcodePath = ref('')

// Paths are typed rather than picked: the file lives on the machine running the slicing service,
// which is not necessarily the machine the browser is on. A desktop shell replaces these with a
// native file dialog and calls the same two methods.
const modelPath = ref('')
const outDir = ref('')

const preview = ref<LayerPreview | null>(null)
const layerLimit = ref(0)
const showTravel = ref(false)
const previewBusy = ref(false)

const log = ref<string[]>([])

function note(message: string) {
  const stamp = new Date().toLocaleTimeString()
  log.value = [`${stamp}  ${message}`, ...log.value].slice(0, 60)
}

function fail(e: unknown) {
  const message = e instanceof Error ? e.message : String(e)
  error.value = message
  note(`错误：${message}`)
}

// The slider cuts the path list down to the layers at or below the chosen height; the request itself
// asks for the whole range once, because a request per slider tick is a request per mouse pixel.
const shownLayers = computed<LayerPreview | null>(() => {
  if (!preview.value) return null
  const limit = Math.min(Math.max(1, layerLimit.value), preview.value.layers.length)
  return { ...preview.value, layers: preview.value.layers.slice(0, limit) }
})

async function refreshDocument() {
  state.value = await client.call<DocumentState>('document.state')
  bed.value = await client.call<BedInfo>('plate.bed', { plate: state.value.current_plate })
  const meshesOut: MeshInfo[] = []
  for (const object of state.value.objects)
    meshesOut.push(await client.call<MeshInfo>('object.mesh', { id: object.id }))
  meshes.value = meshesOut
}

async function refreshPresets() {
  presets.value = await client.call<PresetLists>('preset.list', { kind: 'all' })
  printer.value = state.value?.presets.printer ?? ''
  process.value = state.value?.presets.process ?? ''
  filament.value = state.value?.presets.filaments[0] ?? ''
}

async function start() {
  try {
    status.value = '正在连接切片服务…'
    await refreshDocument()
    await refreshPresets()
    connected.value = true
    status.value = ''
    note('已连接切片服务')
  } catch (e) {
    connected.value = false
    fail(e)
  }
}

async function loadModel() {
  const path = modelPath.value.trim()
  if (!path) {
    error.value = '先填模型文件路径（STL / 3MF / OBJ）'
    return
  }
  busy.value = true
  error.value = ''
  try {
    const added = await client.call<{ objects: { id: number; name: string }[] }>('object.add_file', {
      plate: state.value?.current_plate ?? 1,
      path,
    })
    await refreshDocument()
    note(`已导入 ${added.objects.map((o) => o.name).join('、') || path}`)
  } catch (e) {
    fail(e)
  } finally {
    busy.value = false
  }
}

async function removeObject(id: number) {
  busy.value = true
  try {
    await client.call('object.remove', { id })
    await refreshDocument()
  } catch (e) {
    fail(e)
  } finally {
    busy.value = false
  }
}

async function arrange() {
  busy.value = true
  try {
    await client.call('object.arrange', { plate: state.value?.current_plate ?? 1 })
    note('正在排列…')
  } catch (e) {
    fail(e)
    busy.value = false
  }
}

async function applyPresets() {
  try {
    await client.call('preset.set', { printer: printer.value, process: process.value, filament: filament.value })
    note('已切换预设')
  } catch (e) {
    fail(e)
  }
}

async function slice() {
  if (!state.value) return
  const out = outDir.value.trim()
  if (!out) {
    error.value = '先填 G-code 输出目录'
    return
  }
  busy.value = true
  error.value = ''
  percent.value = 0
  preview.value = null
  try {
    const started = await client.call<{ job: string }>('slice.start', {
      plates: [state.value.current_plate],
      export: { dir: out, name: 'plate' },
    })
    job.value = { job: started.job, state: 'running', percent: 0 }
    note(`开始切片 ${started.job}`)
  } catch (e) {
    fail(e)
    busy.value = false
  }
}

async function cancel() {
  if (!job.value) return
  try {
    await client.call('job.cancel', { job: job.value.job })
    note('已请求取消')
  } catch (e) {
    fail(e)
  }
}

async function afterJobDone(data: Json) {
  const payload = data as { job?: string; ok?: boolean; error?: string }
  busy.value = false
  if (!payload.ok) {
    note(`切片失败：${payload.error ?? '未知原因'}`)
    return
  }
  try {
    const result = await client.call<{ result: { files: { path: string; plate: number; size: number }[] } }>(
      'job.result',
      { job: payload.job },
    )
    gcodePath.value = result.result.files[0]?.path ?? ''
    note(`切片完成：${gcodePath.value}`)
    await loadPreview()
  } catch (e) {
    fail(e)
  }
}

async function loadPreview() {
  if (!state.value) return
  previewBusy.value = true
  try {
    const full = await client.call<LayerPreview>('layer.preview', {
      plate: state.value.current_plate,
      from: 0,
      mode: 'both',
    })
    preview.value = full
    layerLimit.value = full.layers.length
    note(`层预览：${full.layer_count} 层`)
  } catch (e) {
    fail(e)
  } finally {
    previewBusy.value = false
  }
}

let closeEvents: (() => void) | null = null

onMounted(() => {
  void start()
  closeEvents = client.events(
    (event, data) => {
      if (event === 'slice_progress') {
        const payload = data as { phase?: string; percent?: number; layer?: number }
        percent.value = payload.percent ?? percent.value
        phase.value =
          payload.layer !== undefined ? `${payload.phase ?? ''} 第 ${payload.layer} 层` : (payload.phase ?? '')
      } else if (event === 'job_done') {
        void afterJobDone(data)
      } else if (event === 'arrange.done') {
        busy.value = false
        void refreshDocument()
        note('排列完成')
      }
    },
    (open) => {
      connected.value = open
      if (!open) note('事件流断开，正在重连…')
    },
  )
})

onBeforeUnmount(() => closeEvents?.())
</script>

<template>
  <div class="workbench">
    <header class="bar">
      <div class="brand">
        <span class="dot" :class="{ on: connected }"></span>
        <strong>切片工作台</strong>
        <span class="muted">{{ state?.project || '未命名工程' }}</span>
      </div>

      <div v-if="presets" class="presets">
        <select v-model="printer" @change="applyPresets">
          <option v-for="item in presets.printer" :key="item.name" :value="item.name">{{ item.name }}</option>
        </select>
        <select v-model="process" @change="applyPresets">
          <option v-for="item in presets.process" :key="item.name" :value="item.name">{{ item.name }}</option>
        </select>
        <select v-model="filament" @change="applyPresets">
          <option v-for="item in presets.filament" :key="item.name" :value="item.name">{{ item.name }}</option>
        </select>
      </div>

      <div class="actions">
        <button :disabled="busy || !connected || !meshes.length" @click="arrange">排列</button>
        <button class="primary" :disabled="busy || !connected || !meshes.length" @click="slice">切片</button>
        <button v-if="busy" class="ghost" @click="cancel">取消</button>
      </div>
    </header>

    <div class="body">
      <aside class="panel left">
        <h2>导入</h2>
        <input
          v-model="modelPath"
          class="pathInput"
          placeholder="模型绝对路径，如 D:\models\cube.stl"
          @keyup.enter="loadModel"
        />
        <button class="wide" :disabled="busy || !connected" @click="loadModel">导入模型</button>

        <h2>对象</h2>
        <ul class="objects">
          <li v-for="object in state?.objects ?? []" :key="object.id">
            <div class="row">
              <span class="name">{{ object.name }}</span>
              <button class="tiny" @click="removeObject(object.id)">移除</button>
            </div>
            <div class="muted small">
              {{ object.volumes }} 体 / {{ object.instances }} 实例 ·
              {{ (object.bbox.max[0] - object.bbox.min[0]).toFixed(1) }} ×
              {{ (object.bbox.max[1] - object.bbox.min[1]).toFixed(1) }} ×
              {{ (object.bbox.max[2] - object.bbox.min[2]).toFixed(1) }} mm
            </div>
          </li>
          <li v-if="!(state?.objects ?? []).length" class="muted">还没有对象，先导入一个模型。</li>
        </ul>

        <h2>预览</h2>
        <label class="check">
          <input v-model="showTravel" type="checkbox" />
          显示空驶
        </label>
        <button class="wide" :disabled="previewBusy || !connected" @click="loadPreview">
          {{ previewBusy ? '读取中…' : '读取层预览' }}
        </button>
        <div v-if="preview" class="slider">
          <input v-model.number="layerLimit" type="range" :min="1" :max="preview.layers.length" />
          <div class="muted small">
            显示 1 – {{ layerLimit }} / {{ preview.layers.length }} 层 ·
            z = {{ preview.layers[Math.min(layerLimit, preview.layers.length) - 1]?.z.toFixed(2) }} mm
          </div>
        </div>
      </aside>

      <main class="scene">
        <Viewport :bed="bed" :meshes="meshes" :layers="shownLayers" :show-travel="showTravel" />
        <div v-if="busy || job" class="progress">
          <div class="track"><div class="fill" :style="{ width: `${percent}%` }"></div></div>
          <span class="muted small">{{ phase || status || '准备中' }} · {{ percent.toFixed(0) }}%</span>
        </div>
      </main>

      <aside class="panel right">
        <h2>输出</h2>
        <input v-model="outDir" class="pathInput" placeholder="G-code 输出目录" @keyup.enter="slice" />

        <h2>状态</h2>
        <dl class="facts">
          <dt>层预览</dt>
          <dd>{{ preview ? `${preview.layer_count} 层` : '未读取' }}</dd>
          <dt>G-code</dt>
          <dd class="path">{{ gcodePath || '—' }}</dd>
          <dt>打印高度</dt>
          <dd>{{ bed ? `${bed.printable_height.toFixed(0)} mm` : '—' }}</dd>
        </dl>

        <h2>日志</h2>
        <ul class="log">
          <li v-for="(line, index) in log" :key="index">{{ line }}</li>
        </ul>
        <p v-if="error" class="error">{{ error }}</p>
      </aside>
    </div>
  </div>
</template>
