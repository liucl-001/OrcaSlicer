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
  type OverhangPreview,
  type PresetLists,
  type SeamPreview,
  type PlateInfo,
  type SupportsPreview,
  type SupportVolume,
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
const plates = ref<PlateInfo[]>([])

const printer = ref('')
const process = ref('')
const filament = ref('')

const selected = ref<number | null>(null)
const move = ref({ x: 0, y: 0, z: 0 })
const rotateDeg = ref(90)
const scaleFactor = ref(1.1)

const job = ref<JobStatus | null>(null)
const percent = ref(0)
const phase = ref('')
const gcodePath = ref('')

// Paths are typed rather than picked: the file lives on the machine running the slicing service,
// which is not necessarily the machine the browser is on. A desktop shell replaces these with a
// native file dialog and calls the same methods.
const modelPath = ref('')
const projectPath = ref('')
const outDir = ref('')

const previewMode = ref<'none' | 'layer' | 'seam' | 'overhang' | 'supports'>('none')
const preview = ref<LayerPreview | null>(null)
const seam = ref<SeamPreview | null>(null)
const overhangFaces = ref<Record<number, number[]> | null>(null)
const supports = ref<SupportVolume[]>([])
const layerLimit = ref(0)
const showTravel = ref(false)
const previewBusy = ref(false)

const log = ref<string[]>([])

const shownLayers = computed<LayerPreview | null>(() => {
  if (!preview.value) return null
  const limit = Math.min(Math.max(1, layerLimit.value), preview.value.layers.length)
  return { ...preview.value, layers: preview.value.layers.slice(0, limit) }
})

const currentLayerZ = computed(() => {
  const layers = preview.value?.layers
  if (!layers?.length) return null
  return layers[Math.min(Math.max(1, layerLimit.value), layers.length) - 1].z
})

function note(message: string) {
  const stamp = new Date().toLocaleTimeString()
  log.value = [`${stamp}  ${message}`, ...log.value].slice(0, 80)
}

function fail(e: unknown) {
  const message = e instanceof Error ? e.message : String(e)
  error.value = message
  note(`错误：${message}`)
}

async function refreshDocument() {
  state.value = await client.call<DocumentState>('document.state')
  bed.value = await client.call<BedInfo>('plate.bed', { plate: state.value.current_plate })
  const meshesOut: MeshInfo[] = []
  for (const object of state.value.objects)
    meshesOut.push(await client.call<MeshInfo>('object.mesh', { id: object.id }))
  meshes.value = meshesOut
  plates.value = await client.call<PlateInfo[]>('plate.list')
  if (selected.value !== null && !state.value.objects.some((o) => o.id === selected.value))
    selected.value = null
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

async function run(action: () => Promise<void>, label?: string) {
  busy.value = true
  error.value = ''
  try {
    await action()
    if (label) note(label)
  } catch (e) {
    fail(e)
  } finally {
    busy.value = false
  }
}

function loadModel() {
  const path = modelPath.value.trim()
  if (!path) {
    error.value = '先填模型文件路径（STL / 3MF / OBJ）'
    return
  }
  void run(async () => {
    const added = await client.call<{ objects: number[] }>('object.add_file', {
      plate: state.value?.current_plate ?? 1,
      path,
    })
    await refreshDocument()
    note(`已导入 ${path}（现有 ${added.objects.length} 个对象）`)
  })
}

function newProject() {
  void run(async () => {
    await client.call('document.new')
    preview.value = null
    seam.value = null
    overhangFaces.value = null
    await refreshDocument()
    note('新建工程')
  })
}

function openProject() {
  const path = projectPath.value.trim()
  if (!path) {
    error.value = '先填工程文件路径（.3mf）'
    return
  }
  void run(async () => {
    await client.call('document.open', { path })
    preview.value = null
    await refreshDocument()
    note(`已打开 ${path}`)
  })
}

function saveProject() {
  const path = projectPath.value.trim()
  if (!path) {
    error.value = '先填工程文件路径（.3mf）'
    return
  }
  void run(async () => {
    const saved = await client.call<{ path: string; size: number }>('document.save', { path })
    note(`工程已保存 ${saved.path}（${(saved.size / 1024).toFixed(0)} KB）`)
  })
}

function removeObject(id: number) {
  void run(async () => {
    await client.call('object.remove', { id })
    await refreshDocument()
    note('已移除对象')
  })
}

function duplicate() {
  const id = selected.value
  if (id === null) {
    error.value = '先选一个对象'
    return
  }
  void run(async () => {
    const out = await client.call<{ ids: number[] }>('object.duplicate', { id, count: 1 })
    await refreshDocument()
    note(`已复制为 #${out.ids.join(', #')}`)
  })
}

function applyMove() {
  const id = selected.value
  if (id === null) return
  void run(async () => {
    await client.call('object.transform', { id, translate: [move.value.x, move.value.y, move.value.z] })
    await refreshDocument()
    note(`已移动 (${move.value.x}, ${move.value.y}, ${move.value.z})`)
  })
}

function applyRotate() {
  const id = selected.value
  if (id === null) return
  void run(async () => {
    await client.call('object.transform', { id, rotate: rotateDeg.value })
    await refreshDocument()
    note(`已旋转 ${rotateDeg.value}°`)
  })
}

function applyScale() {
  const id = selected.value
  if (id === null) return
  void run(async () => {
    await client.call('object.transform', { id, scale: scaleFactor.value })
    await refreshDocument()
    note(`已缩放 ×${scaleFactor.value}`)
  })
}

function arrange() {
  void run(async () => {
    await client.call('object.arrange', { plate: state.value?.current_plate ?? 1 })
    note('正在排列…')
  })
}

function addPlate() {
  void run(async () => {
    await client.call('plate.add', {})
    await refreshDocument()
    note('已新增盘')
  })
}

function selectPlate(plate: number) {
  void run(async () => {
    await client.call('plate.select', { plate })
    preview.value = null
    await refreshDocument()
  })
}

function applyPresets() {
  void run(async () => {
    await client.call('preset.set', {
      printer: printer.value,
      process: process.value,
      filament: filament.value,
    })
    note('已切换预设')
  })
}

function slice() {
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
  void (async () => {
    try {
      const started = await client.call<{ job: string }>('slice.start', {
        plates: [state.value!.current_plate],
        export: { dir: out, name: 'plate' },
      })
      job.value = { job: started.job, state: 'running', percent: 0 }
      note(`开始切片 ${started.job}`)
    } catch (e) {
      fail(e)
      busy.value = false
    }
  })()
}

function cancel() {
  if (!job.value) return
  void run(async () => {
    await client.call('job.cancel', { job: job.value!.job })
    note('已请求取消')
  })
}

async function afterJobDone(data: unknown) {
  const payload = data as { job?: string; ok?: boolean; error?: string }
  busy.value = false
  // The job is over either way; leaving it set would keep the progress bar on screen forever.
  job.value = null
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
    if (previewMode.value === 'none' || previewMode.value === 'layer') void showLayers()
  } catch (e) {
    fail(e)
  }
}

async function showLayers() {
  if (!state.value) return
  previewBusy.value = true
  previewMode.value = 'layer'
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

async function showSeam() {
  if (!state.value) return
  previewBusy.value = true
  previewMode.value = 'seam'
  preview.value = null
  try {
    seam.value = await client.call<SeamPreview>('seam.preview', { plate: state.value.current_plate })
    note(`接缝：${seam.value.count} 点`)
  } catch (e) {
    fail(e)
  } finally {
    previewBusy.value = false
  }
}

async function showOverhang() {
  if (!state.value) return
  previewBusy.value = true
  previewMode.value = 'overhang'
  preview.value = null
  seam.value = null
  try {
    const out = await client.call<OverhangPreview>('overhang.preview', {
      plate: state.value.current_plate,
      angle: 45,
    })
    // Facet ids are per volume; the merged mesh numbers them across all volumes in order, so the
    // per-volume ids are shifted by the facets that came before. The result stays keyed by object,
    // because each object has its own vertex buffer.
    const byObject: Record<number, number[]> = {}
    for (const group of out.faces) {
      const mesh = meshes.value.find((m) => m.id === group.object)
      if (!mesh) continue
      let base = 0
      for (const part of mesh.parts) {
        if (part.name === group.volume) break
        base += part.facets
      }
      const list = (byObject[group.object] ??= [])
      for (const face of group.faces) list.push(base + face)
    }
    overhangFaces.value = byObject
    note(`悬垂面：${Object.values(byObject).reduce((n, list) => n + list.length, 0)} 个（角度 ${out.angle}°）`)
  } catch (e) {
    fail(e)
  } finally {
    previewBusy.value = false
  }
}

async function showSupports() {
  if (!state.value) return
  previewBusy.value = true
  previewMode.value = 'supports'
  preview.value = null
  seam.value = null
  overhangFaces.value = null
  try {
    const out = await client.call<SupportsPreview>('supports.preview', { plate: state.value.current_plate })
    supports.value = out.volumes
    const enforcers = out.volumes.filter((v) => v.role === 'enforcer').length
    const blockers = out.volumes.length - enforcers
    note(`支撑：${enforcers} 个强制区 / ${blockers} 个阻挡区${out.result.sliced ? `，已切片支撑 ${out.result.segments ?? 0} 段` : ''}`)
  } catch (e) {
    fail(e)
  } finally {
    previewBusy.value = false
  }
}

function clearPreview() {
  previewMode.value = 'none'
  preview.value = null
  seam.value = null
  overhangFaces.value = null
  supports.value = []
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

    <div v-if="plates.length > 1" class="plates">
      <button
        v-for="plate in plates"
        :key="plate.plate"
        class="tab"
        :class="{ active: plate.plate === (state?.current_plate ?? 1) }"
        @click="selectPlate(plate.plate)"
      >
        盘 {{ plate.plate }}
      </button>
      <button class="tab add" @click="addPlate">＋</button>
    </div>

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

        <h2>工程</h2>
        <input
          v-model="projectPath"
          class="pathInput"
          placeholder="工程绝对路径，如 D:\models\part.3mf"
        />
        <div class="row gap">
          <button :disabled="busy || !connected" @click="newProject">新建</button>
          <button :disabled="busy || !connected" @click="openProject">打开</button>
          <button :disabled="busy || !connected" @click="saveProject">保存</button>
        </div>

        <h2>对象</h2>
        <ul class="objects">
          <li
            v-for="object in state?.objects ?? []"
            :key="object.id"
            :class="{ selected: object.id === selected }"
            @click="selected = object.id"
          >
            <div class="row">
              <span class="name">#{{ object.id }} {{ object.name }}</span>
              <button class="tiny" @click.stop="removeObject(object.id)">移除</button>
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

        <h2>变换{{ selected === null ? '（先选对象）' : ` #${selected}` }}</h2>
        <div class="grid-3">
          <input v-model.number="move.x" class="num" type="number" step="1" title="X 位移" />
          <input v-model.number="move.y" class="num" type="number" step="1" title="Y 位移" />
          <input v-model.number="move.z" class="num" type="number" step="1" title="Z 位移" />
          <button class="tiny" :disabled="busy || selected === null" @click="applyMove">移动</button>
        </div>
        <div class="grid-2">
          <input v-model.number="rotateDeg" class="num" type="number" step="15" title="绕 Z 旋转角度（度）" />
          <button class="tiny" :disabled="busy || selected === null" @click="applyRotate">旋转 °</button>
        </div>
        <div class="grid-2">
          <input v-model.number="scaleFactor" class="num" type="number" step="0.05" title="缩放比例" />
          <button class="tiny" :disabled="busy || selected === null" @click="applyScale">缩放 ×</button>
        </div>
        <div class="chips">
          <button class="tiny" :disabled="busy || selected === null" @click="duplicate">复制一份</button>
          <button class="tiny" :disabled="busy || !connected" @click="addPlate">新增盘</button>
        </div>

        <h2>预览</h2>
        <div class="chips">
          <button class="tiny" :class="{ active: previewMode === 'layer' }" :disabled="previewBusy || !connected" @click="showLayers">
            层
          </button>
          <button class="tiny" :class="{ active: previewMode === 'seam' }" :disabled="previewBusy || !connected" @click="showSeam">
            接缝
          </button>
          <button class="tiny" :class="{ active: previewMode === 'overhang' }" :disabled="previewBusy || !connected" @click="showOverhang">
            悬垂
          </button>
          <button class="tiny" :class="{ active: previewMode === 'supports' }" :disabled="previewBusy || !connected" @click="showSupports">
            支撑
          </button>
          <button class="tiny" :disabled="previewMode === 'none'" @click="clearPreview">关闭</button>
        </div>
        <label class="check">
          <input v-model="showTravel" type="checkbox" />
          显示空驶
        </label>
        <div v-if="preview" class="slider">
          <input v-model.number="layerLimit" type="range" :min="1" :max="preview.layers.length" />
          <div class="muted small">
            显示 1 – {{ layerLimit }} / {{ preview.layers.length }} 层 ·
            z = {{ currentLayerZ?.toFixed(2) }} mm
          </div>
        </div>
      </aside>

      <main class="scene">
        <Viewport
          :bed="bed"
          :meshes="meshes"
          :layers="shownLayers"
          :seam="seam"
          :overhang="overhangFaces"
          :supports="supports"
          :show-travel="showTravel"
        />
        <div v-if="busy" class="progress">
          <div class="track"><div class="fill" :style="{ width: `${percent}%` }"></div></div>
          <span class="muted small">{{ phase || status || '准备中' }} · {{ percent.toFixed(0) }}%</span>
        </div>
      </main>

      <aside class="panel right">
        <h2>输出</h2>
        <input v-model="outDir" class="pathInput" placeholder="G-code 输出目录" @keyup.enter="slice" />

        <h2>状态</h2>
        <dl class="facts">
          <dt>对象</dt>
          <dd>{{ state?.objects.length ?? 0 }} 个 / {{ plates.length || 1 }} 盘</dd>
          <dt>预览</dt>
          <dd>
            {{ preview ? `${preview.layer_count} 层` : previewMode === 'seam' ? '接缝' : previewMode === 'overhang' ? '悬垂' : '未读取' }}
          </dd>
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
