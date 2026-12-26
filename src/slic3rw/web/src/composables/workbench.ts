// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// All the workbench's state and every call it makes. The components only render and dispatch, so the
// behaviour can be read in one place instead of being spread across templates — and so a second
// layout (a narrower panel, a docked preview) can reuse it without copying any of it.

import { computed, onBeforeUnmount, ref } from 'vue'
import {
  SlicerClient,
  type BedInfo,
  type DocumentState,
  type LayerPreview,
  type MeshInfo,
  type PlateInfo,
  type PresetLists,
  type SeamPreview,
  type SupportVolume,
  type SupportsPreview,
} from '../lib/slicer'

/** The three tabs of the wx app that have nothing to do with slicing (Device, Calibration) are not
 *  here: this workbench is the Prepare/Preview half of the program. */
export type Stage = 'prepare' | 'preview'

/** Right-hand parameter pages, in the order TabCtrl shows them. */
export type ParamPage = 'global' | 'objects' | 'layer' | 'filament' | 'printer'

export type PreviewKind = 'none' | 'layer' | 'seam' | 'overhang' | 'supports'

export interface LogLine {
  time: string
  text: string
}

export function useWorkbench() {
  const client = new SlicerClient()

  const connected = ref(false)
  const busy = ref(false)
  const error = ref('')
  const stage = ref<Stage>('prepare')
  const page = ref<ParamPage>('global')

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

  const idle = ref(true)
  const percent = ref(0)
  const phase = ref('')
  const gcodePath = ref('')

  const modelPath = ref('')
  const projectPath = ref('')
  const outDir = ref('')

  const previewKind = ref<PreviewKind>('none')
  const preview = ref<LayerPreview | null>(null)
  const seam = ref<SeamPreview | null>(null)
  const overhangFaces = ref<Record<number, number[]> | null>(null)
  const supports = ref<SupportVolume[]>([])
  const layerLimit = ref(0)
  const showTravel = ref(false)
  const previewBusy = ref(false)

  const log = ref<LogLine[]>([])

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

  const hasObjects = computed(() => (state.value?.objects.length ?? 0) > 0)

  function note(text: string) {
    const time = new Date().toLocaleTimeString()
    log.value = [{ time, text }, ...log.value].slice(0, 200)
  }

  function fail(e: unknown) {
    const message = e instanceof Error ? e.message : String(e)
    error.value = message
    note(`错误：${message}`)
  }

  async function refreshDocument() {
    const doc = await client.call<DocumentState>('document.state')
    state.value = doc
    bed.value = await client.call<BedInfo>('plate.bed', { plate: doc.current_plate })
    const next: MeshInfo[] = []
    for (const object of doc.objects)
      next.push(await client.call<MeshInfo>('object.mesh', { id: object.id }))
    meshes.value = next
    plates.value = await client.call<PlateInfo[]>('plate.list')
    if (selected.value !== null && !doc.objects.some((o) => o.id === selected.value))
      selected.value = null
  }

  async function refreshPresets() {
    presets.value = await client.call<PresetLists>('preset.list', { kind: 'all' })
    printer.value = state.value?.presets.printer ?? ''
    process.value = state.value?.presets.process ?? ''
    filament.value = state.value?.presets.filaments[0] ?? ''
  }

  async function connect() {
    try {
      await refreshDocument()
      await refreshPresets()
      connected.value = true
      note('已连接切片服务')
    } catch (e) {
      connected.value = false
      fail(e)
    }
  }

  async function run(action: () => Promise<void>) {
    busy.value = true
    error.value = ''
    try {
      await action()
    } catch (e) {
      fail(e)
    } finally {
      busy.value = false
    }
  }

  // ---- document ------------------------------------------------------------------------------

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
      clearPreview()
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
      clearPreview()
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

  // ---- objects -------------------------------------------------------------------------------

  function removeObject(id: number) {
    void run(async () => {
      await client.call('object.remove', { id })
      await refreshDocument()
      note('已移除对象')
    })
  }

  function duplicate() {
    const id = selected.value
    if (id === null) return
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

  function selectObject(id: number) {
    selected.value = id
  }

  // ---- plates --------------------------------------------------------------------------------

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
      clearPreview()
      await refreshDocument()
    })
  }

  // ---- presets -------------------------------------------------------------------------------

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

  // ---- slicing -------------------------------------------------------------------------------

  function slice() {
    const doc = state.value
    if (!doc) return
    const out = outDir.value.trim()
    if (!out) {
      error.value = '先填 G-code 输出目录'
      return
    }
    busy.value = true
    idle.value = false
    error.value = ''
    percent.value = 0
    preview.value = null
    void (async () => {
      try {
        const started = await client.call<{ job: string }>('slice.start', {
          plates: [doc.current_plate],
          export: { dir: out, name: 'plate' },
        })
        note(`开始切片 ${started.job}`)
      } catch (e) {
        busy.value = false
        idle.value = true
        fail(e)
      }
    })()
  }

  function cancel() {
    void run(async () => {
      await client.call('job.cancel', {})
      note('已请求取消')
    })
  }

  async function afterJobDone(data: unknown) {
    const payload = data as { job?: string; ok?: boolean; error?: string }
    busy.value = false
    idle.value = true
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
      // Slicing is what makes the preview meaningful, so step into it the way the wx app does when
      // it switches to the Preview tab after a slice.
      stage.value = 'preview'
      await showLayers()
    } catch (e) {
      fail(e)
    }
  }

  // ---- preview -------------------------------------------------------------------------------

  function clearPreview() {
    previewKind.value = 'none'
    preview.value = null
    seam.value = null
    overhangFaces.value = null
    supports.value = []
  }

  async function showLayers() {
    const doc = state.value
    if (!doc) return
    previewBusy.value = true
    previewKind.value = 'layer'
    try {
      const full = await client.call<LayerPreview>('layer.preview', {
        plate: doc.current_plate,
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
    const doc = state.value
    if (!doc) return
    previewBusy.value = true
    previewKind.value = 'seam'
    preview.value = null
    try {
      seam.value = await client.call<SeamPreview>('seam.preview', { plate: doc.current_plate })
      note(`接缝：${seam.value.count} 点`)
    } catch (e) {
      fail(e)
    } finally {
      previewBusy.value = false
    }
  }

  async function showOverhang() {
    const doc = state.value
    if (!doc) return
    previewBusy.value = true
    previewKind.value = 'overhang'
    preview.value = null
    seam.value = null
    try {
      const out = await client.call<{ angle: number; faces: { object: number; volume: string; faces: number[] }[] }>(
        'overhang.preview',
        { plate: doc.current_plate, angle: 45 },
      )
      // Facet ids are per volume; each object's merged mesh numbers them across its volumes in
      // order, so the per-volume ids are shifted by the facets that came before.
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
      const total = Object.values(byObject).reduce((n, list) => n + list.length, 0)
      note(`悬垂面：${total} 个（角度 ${out.angle}°）`)
    } catch (e) {
      fail(e)
    } finally {
      previewBusy.value = false
    }
  }

  async function showSupports() {
    const doc = state.value
    if (!doc) return
    previewBusy.value = true
    previewKind.value = 'supports'
    preview.value = null
    seam.value = null
    overhangFaces.value = null
    try {
      const out = await client.call<SupportsPreview>('supports.preview', { plate: doc.current_plate })
      supports.value = out.volumes
      const enforcers = out.volumes.filter((v) => v.role === 'enforcer').length
      note(`支撑：${enforcers} 个强制区 / ${out.volumes.length - enforcers} 个阻挡区`)
    } catch (e) {
      fail(e)
    } finally {
      previewBusy.value = false
    }
  }

  let closeEvents: (() => void) | null = null

  function start() {
    void connect()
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
  }

  onBeforeUnmount(() => closeEvents?.())

  return {
    // state
    connected,
    busy,
    idle,
    error,
    stage,
    page,
    state,
    bed,
    meshes,
    presets,
    plates,
    printer,
    process,
    filament,
    selected,
    move,
    rotateDeg,
    scaleFactor,
    percent,
    phase,
    gcodePath,
    modelPath,
    projectPath,
    outDir,
    previewKind,
    preview,
    seam,
    overhangFaces,
    supports,
    layerLimit,
    showTravel,
    previewBusy,
    log,
    // derived
    shownLayers,
    currentLayerZ,
    hasObjects,
    // actions
    start,
    loadModel,
    newProject,
    openProject,
    saveProject,
    removeObject,
    duplicate,
    applyMove,
    applyRotate,
    applyScale,
    arrange,
    selectObject,
    addPlate,
    selectPlate,
    applyPresets,
    slice,
    cancel,
    clearPreview,
    showLayers,
    showSeam,
    showOverhang,
    showSupports,
  }
}
