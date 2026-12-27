// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// All the workbench's state and every call it makes. The components only render and dispatch, so the
// behaviour can be read in one place instead of being spread across templates — and so a second
// layout (a narrower panel, a docked preview) can reuse it without copying any of it.

import { computed, onBeforeUnmount, ref } from 'vue'
import type { GizmoMode, TransformDelta } from '../lib/gizmo'
import {
  SlicerClient,
  type BedInfo,
  type BedTexture,
  type DocumentState,
  type FilamentSlot,
  type FilamentSlots,
  type GcodeStatistics,
  type GcodeThumbnail,
  type LayerPreview,
  type MeshInfo,
  type PlateInfo,
  type PresetLists,
  type PresetSchema,
  type PrinterInfo,
  type SeamPreview,
  type SettingsKind,
  type ShadowState,
  type SupportVolume,
  type SupportsPreview,
  type ToolpathPreview,
} from '../lib/slicer'
import { error as noticeError, info as noticeInfo, openDialog, success as noticeSuccess, toast, warning as noticeWarning } from '../lib/notifications'
import { t } from './i18n'
import { blankMenu, objectMenu } from '../lib/menu'

/** The tabs of the wx app (MainFrame.cpp:465): Prepare, Preview and Device. Each stage owns its own
 *  screen — the Prepare tab does not show the preview strip and the Device tab does not show the
 *  parameter tree — which is what keeps the window from turning into one pile of every control at
 *  once (D-026). Calibration is not here yet. */
export type Stage = 'prepare' | 'preview' | 'device'

/** Right-hand parameter pages, in the order TabCtrl shows them. */
export type ParamPage = 'global' | 'objects' | 'layer' | 'filament' | 'printer'

export type PreviewKind = 'none' | 'layer' | 'toolpath' | 'seam' | 'overhang' | 'supports'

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
  /** The vendor build-plate picture of the selected machine, as the wx 3D bed wears it. Empty while
   *  it is being fetched and for a machine the vendor shipped no texture with. */
  const bedSvg = ref('')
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
  /** Which gizmo handles are on the canvas, and with it which drag the user is about to make. */
  const gizmo = ref<GizmoMode>(null)

  /** Pick the handle set, or put it away when the same mode is chosen twice. */
  function setGizmo(mode: GizmoMode) {
    gizmo.value = mode
  }

  const idle = ref(true)
  const percent = ref(0)
  const phase = ref('')
  const gcodePath = ref('')

  const modelPath = ref('')
  const projectPath = ref('')
  const outDir = ref('')

  const previewKind = ref<PreviewKind>('none')
  const preview = ref<LayerPreview | null>(null)
  const toolpath = ref<ToolpathPreview | null>(null)
  const roleVisible = ref<Record<number, boolean>>({})
  const thumbnail = ref<GcodeThumbnail | null>(null)
  const statistics = ref<GcodeStatistics | null>(null)
  const seam = ref<SeamPreview | null>(null)
  const overhangFaces = ref<Record<number, number[]> | null>(null)
  const supports = ref<SupportVolume[]>([])
  const layerLimit = ref(0)
  const showTravel = ref(false)
  const previewBusy = ref(false)

  const printers = ref<PrinterInfo[]>([])
  const slots = ref<FilamentSlot[]>([])
  const extruders = ref(0)
  const nozzles = ref(0)

  const schema = ref<PresetSchema | null>(null)
  const schemaKind = ref<SettingsKind>('process')
  const schemaQuery = ref('')
  const configValues = ref<Record<string, unknown>>({})
  /** Keys this page changed and did not save yet — the service reports them, the page marks them. */
  const dirtyKeys = ref<Set<string>>(new Set())

  const plateName = ref('')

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

  /** A request the page can already tell is wrong (no path typed). It is news, not a failure of the
   *  service, but it reaches the user the same way so there is one voice for "this cannot happen". */
  function complain(message: string) {
    error.value = message
    noticeWarning(message)
  }

  function fail(e: unknown) {
    const message = e instanceof Error ? e.message : String(e)
    error.value = message
    note(t('app.error', { message }))
    // The one place a failure becomes visible: the notification centre, not a per-page banner.
    noticeError(message, { title: t('notice.failed') })
  }

  // ---- the shadow -----------------------------------------------------------------------------
  //
  // Every settings change the service accepts — switching the machine, swapping a spool, typing a
  // value — lands in its shadow and comes back as a revision number, both in the reply and as a
  // `shadow_changed` event. This page keeps the highest revision it has seen, quotes it when it
  // slices, and reloads its panels when an event carries a revision it never saw itself: that is how
  // two views of the same machine stay in step instead of one of them silently going stale.
  const shadow = ref<ShadowState | null>(null)
  const knownRev = ref(0)
  const settingsWrites = ref(0)

  /** Calls anything that changes what the service holds — a setting, a machine switch, a plate or an
   *  object — and folds the revision it answers with into what this page knows. Every write counts as
   *  one write in flight, so an event that lands while its own request is still open is not mistaken
   *  for another window's edit and does not yank the field the user is typing in. */
  async function shadowCall<T>(method: string, params: Record<string, unknown>): Promise<T> {
    settingsWrites.value += 1
    try {
      const out = await client.call<T>(method, params)
      const rev = (out as { rev?: unknown } | null)?.rev
      if (typeof rev === 'number') knownRev.value = Math.max(knownRev.value, rev)
      return out
    } finally {
      settingsWrites.value -= 1
    }
  }

  async function loadShadow() {
    shadow.value = await client.call<ShadowState>('shadow.state')
    knownRev.value = Math.max(knownRev.value, shadow.value.rev)
  }

  async function applyShadow(next: ShadowState) {
    // A revision this page produced (or one already merged into the panels) needs no reload: doing
    // one would fight the field the user is typing in.
    const known = next.rev <= knownRev.value || settingsWrites.value > 0
    shadow.value = next
    knownRev.value = Math.max(knownRev.value, next.rev)
    if (known) return
    // Someone else moved a parameter this page shows. Everything that reads the shadow is reloaded,
    // not just the page in front: a machine switch changes the top bar's names, the plate, the slots
    // and the process at once, and reloading only the visible page leaves the rest of the window
    // describing a state the service no longer has.
    await refreshPresets()
    await refreshMachine()
    await refreshDocument()
    note(t('log.shadowRemote', { rev: next.rev }))
    noticeInfo(t('notice.shadowRemote', { rev: next.rev }))
  }

  /** Writes the shadow into the preset files, exactly like the GUI's save-preset button. */
  function savePresets() {
    void run(async () => {
      const out = await shadowCall<{ saved: { kind: string; name: string }[] }>('shadow.commit', {})
      shadow.value = await client.call<ShadowState>('shadow.state')
      note(t('log.shadowSaved', { count: out.saved.length }))
      noticeSuccess(t('notice.shadowSaved', { count: out.saved.length }))
    })
  }

  function discardPresets() {
    void run(async () => {
      await shadowCall('shadow.discard', {})
      shadow.value = await client.call<ShadowState>('shadow.state')
      await loadSettings(schemaKind.value)
      note(t('log.shadowDiscarded'))
      noticeInfo(t('notice.shadowDiscarded'))
    })
  }

  async function refreshDocument() {
    const doc = await client.call<DocumentState>('document.state')
    state.value = doc
    bed.value = await client.call<BedInfo>('plate.bed', { plate: doc.current_plate })
    // Fetched alongside the bed, and only when the machine has one: the picture is the vendor's own
    // and is the same for every plate, so a switch of machine is what triggers a reload.
    if (bed.value?.texture) {
      const texture = await client.call<BedTexture>('bed.texture')
      bedSvg.value = texture.found ? texture.svg : ''
    } else {
      bedSvg.value = ''
    }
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

  /** Machines, filament slots and the settings rows all describe the same preset bundle, so they are
   *  loaded together: switching a printer changes which machine the plate draws and how many slots
   *  exist, and a settings edit changes the values the rows show. */
  async function refreshMachine() {
    const machines = await client.call<{ printers: PrinterInfo[]; selected: string }>('printer.list')
    printers.value = machines.printers
    printer.value = machines.selected
    const loaded = await client.call<FilamentSlots>('filament.slots')
    slots.value = loaded.slots
    extruders.value = loaded.extruders
    nozzles.value = loaded.nozzles
    await loadSettings(schemaKind.value)
  }

  async function connect() {
    try {
      await refreshDocument()
      await refreshPresets()
      await refreshMachine()
      await loadShadow()
      connected.value = true
      note(t('log.connected'))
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
      complain(t('err.modelPath'))
      return
    }
    void run(async () => {
      const added = await shadowCall<{ objects: number[] }>('object.add_file', {
        plate: state.value?.current_plate ?? 1,
        path,
      })
      await refreshDocument()
      note(t('log.imported', { path, objects: added.objects.length }))
    })
  }

  function newProject() {
    void run(async () => {
      await shadowCall('document.new', {})
      clearPreview()
      await refreshDocument()
      note(t('log.new'))
    })
  }

  function openProject() {
    const path = projectPath.value.trim()
    if (!path) {
      complain(t('err.projectPath'))
      return
    }
    void run(async () => {
      await shadowCall('document.open', { path })
      clearPreview()
      await refreshDocument()
      note(t('log.opened', { path }))
    })
  }

  function saveProject() {
    const path = projectPath.value.trim()
    if (!path) {
      complain(t('err.projectPath'))
      return
    }
    void run(async () => {
      const saved = await client.call<{ path: string; size: number }>('document.save', { path })
      note(t('log.saved', { path: saved.path, size: (saved.size / 1024).toFixed(0) }))
    })
  }

  // ---- objects -------------------------------------------------------------------------------

  function removeObject(id: number) {
    void run(async () => {
      await shadowCall('object.remove', { id })
      await refreshDocument()
      note(t('log.objectRemoved'))
    })
  }

  function duplicate() {
    const id = selected.value
    if (id === null) return
    void run(async () => {
      const out = await shadowCall<{ ids: number[] }>('object.duplicate', { id, count: 1 })
      await refreshDocument()
      note(t('log.objectDuplicated', { ids: out.ids.join(', #') }))
    })
  }

  function applyMove() {
    const id = selected.value
    if (id === null) return
    void run(async () => {
      await shadowCall('object.transform', { id, translate: [move.value.x, move.value.y, move.value.z] })
      await refreshDocument()
      note(t('log.moved', { x: move.value.x, y: move.value.y, z: move.value.z }))
    })
  }

  function applyRotate() {
    const id = selected.value
    if (id === null) return
    void run(async () => {
      await shadowCall('object.transform', { id, rotate: rotateDeg.value })
      await refreshDocument()
      note(t('log.rotated', { degrees: rotateDeg.value }))
    })
  }

  function applyScale() {
    const id = selected.value
    if (id === null) return
    void run(async () => {
      await shadowCall('object.transform', { id, scale: scaleFactor.value })
      await refreshDocument()
      note(t('log.scaled', { factor: scaleFactor.value }))
    })
  }

  /** What a gizmo drag left behind, applied as one `object.transform` call. The delta is already in
   *  the service's units (millimetres, degrees, factor), so nothing is converted here. */
  function applyTransform(delta: TransformDelta) {
    const id = selected.value
    if (id === null) return
    void run(async () => {
      await shadowCall('object.transform', { id, ...delta })
      await refreshDocument()
      if (delta.translate) {
        const [x, y, z] = delta.translate
        note(t('log.moved', { x, y, z }))
      } else if (delta.rotate !== undefined) {
        note(t('log.rotated', { degrees: delta.rotate }))
      } else if (delta.scale !== undefined) {
        note(t('log.scaled', { factor: delta.scale }))
      }
    })
  }

  function arrange() {
    void run(async () => {
      await client.call('object.arrange', { plate: state.value?.current_plate ?? 1 })
      note(t('log.arranging'))
    })
  }

  /** The instance buttons of the canvas toolbar act on the selected object, like the wx toolbar,
   *  which greys them out when nothing is selected. */
  function addInstance(count = 1) {
    const id = selected.value
    if (id === null) return
    void run(async () => {
      await shadowCall('object.add_instance', { id, count })
      note(t('log.instances', { count }))
    })
  }

  function removeInstance(count = 1) {
    const id = selected.value
    if (id === null) return
    void run(async () => {
      await shadowCall('object.remove_instance', { id, count })
      note(t('log.instances', { count: -count }))
    })
  }

  /** Lays the model flat: the orientation pass runs as a UI job and announces itself when done. */
  function orient() {
    void run(async () => {
      await client.call('object.orient')
      note(t('log.orienting'))
    })
  }

  /** Splits the selected object the two ways the toolbar offers: into separate objects, or into
   *  separate parts of the same object. Both write the document, so they go through the shadow. */
  function split(mode: 'objects' | 'parts') {
    const id = selected.value
    if (id === null) return
    void run(async () => {
      await shadowCall('object.split', { id, mode })
      note(t(mode === 'objects' ? 'log.splitObjects' : 'log.splitParts'))
    })
  }

  /** The layer-height ranges of the selected object, as the service keeps them. Variable layer height
   *  is a range list on one object, not a canvas mode: the slicing parameters panel shows the same
   *  thing under the object's own settings. */
  const layerRanges = ref<{ from: number; to: number; height: number }[]>([])

  async function refreshLayerRanges() {
    const id = selected.value
    if (id === null) {
      layerRanges.value = []
      return
    }
    try {
      const result = await client.call<{ ranges?: { from: number; to: number; height: number }[] }>(
        'object.layer_height',
        { id, clear: false, from: 0, to: 0, height: 0, list: true },
      )
      layerRanges.value = result.ranges ?? []
    } catch {
      layerRanges.value = []
    }
  }

  function setLayerHeight(from: number, to: number, height: number) {
    const id = selected.value
    if (id === null) return
    void run(async () => {
      const result = await shadowCall('object.layer_height', { id, from, to, height })
      const payload = result as { ranges?: { from: number; to: number; height: number }[] } | undefined
      layerRanges.value = payload?.ranges ?? []
      note(t('log.layerRange', { from, to, height }))
    })
  }

  function clearLayerHeights() {
    const id = selected.value
    if (id === null) return
    void run(async () => {
      await shadowCall('object.layer_height', { id, clear: true })
      layerRanges.value = []
      note(t('log.layerCleared'))
    })
  }

  /** Picking a part on the canvas opens the object page, the way the wx plater switches its parameter
   *  panel to the selected object instead of leaving the global page up. */
  function selectObject(id: number | null) {
    selected.value = id
    if (id !== null && page.value === 'global') page.value = 'objects'
  }

  /** Where the open canvas menu sits, and which object it belongs to. One menu for the whole app. */
  const menu = ref<{ id: number | null; x: number; y: number } | null>(null)

  function openMenu(payload: { id: number | null; x: number; y: number }) {
    if (payload.id !== null) selected.value = payload.id
    menu.value = payload
  }

  function closeMenu() {
    menu.value = null
  }

  const menuItems = computed(() =>
    menu.value && menu.value.id !== null ? objectMenu(busy.value) : blankMenu(busy.value),
  )

  /** Midpoint of the plate, from the polygon the service sends. Used to centre a part. */
  function bedCenter(): [number, number] | null {
    const shape = bed.value?.shape
    if (!shape?.length) return null
    const xs = shape.map((point) => point[0])
    const ys = shape.map((point) => point[1])
    return [(Math.min(...xs) + Math.max(...xs)) / 2, (Math.min(...ys) + Math.max(...ys)) / 2]
  }

  function selectedBox() {
    const id = selected.value
    if (id === null) return null
    return state.value?.objects.find((object) => object.id === id)?.bbox ?? null
  }

  function centerSelected() {
    const box = selectedBox()
    const center = bedCenter()
    if (!box || !center) return
    const dx = center[0] - (box.min[0] + box.max[0]) / 2
    const dy = center[1] - (box.min[1] + box.max[1]) / 2
    void run(async () => {
      await shadowCall('object.transform', { id: selected.value, translate: [dx, dy, 0] })
      await refreshDocument()
      note(t('log.centered'))
    })
  }

  function dropSelected() {
    const box = selectedBox()
    if (!box) return
    const dz = -box.min[2]
    void run(async () => {
      await shadowCall('object.transform', { id: selected.value, translate: [0, 0, dz] })
      await refreshDocument()
      note(t('log.dropped'))
    })
  }

  /** What a menu item does. An unknown id is ignored rather than guessed at, so a stale menu left
   *  open across a rebuild cannot fire the wrong action. */
  function pickMenu(item: string) {
    const target = menu.value?.id ?? null
    closeMenu()
    switch (item) {
      case 'duplicate':
        duplicate()
        break
      case 'remove':
        if (target !== null) removeObject(target)
        break
      case 'center':
        centerSelected()
        break
      case 'drop':
        dropSelected()
        break
      case 'add':
        loadModel()
        break
      case 'arrange':
        arrange()
        break
      case 'addplate':
        addPlate()
        break
      default:
        break
    }
  }

  // ---- plates --------------------------------------------------------------------------------

  function addPlate() {
    void run(async () => {
      await shadowCall('plate.add', {})
      await refreshDocument()
      note(t('log.plateAdded'))
    })
  }

  function selectPlate(plate: number) {
    void run(async () => {
      await shadowCall('plate.select', { plate })
      clearPreview()
      await refreshDocument()
    })
  }

  /** The plate strip: the wx app's PartPlate list has exactly these four verbs, and a copy is how a
   *  second plate gets a starting point instead of an empty bed. */
  function duplicatePlate(plate: number) {
    void run(async () => {
      const out = await shadowCall<{ plate: number; plates: number }>('plate.duplicate', { plate })
      await refreshDocument()
      note(t('log.plateDuplicated', { plate: out.plate, plates: out.plates }))
    })
  }

  function removePlate(plate: number) {
    void run(async () => {
      const out = await shadowCall<{ plates: number }>('plate.remove', { plate })
      clearPreview()
      await refreshDocument()
      note(t('log.plateRemoved', { plate, plates: out.plates }))
    })
  }

  function renamePlate(plate: number, name: string) {
    const trimmed = name.trim()
    if (!trimmed) return
    void run(async () => {
      await shadowCall('plate.rename', { plate, name: trimmed })
      await refreshDocument()
      note(t('log.plateRenamed', { plate, name: trimmed }))
    })
  }

  // ---- presets -------------------------------------------------------------------------------

  function applyPresets() {
    void run(async () => {
      await shadowCall('preset.set', {
        printer: printer.value,
        process: process.value,
        filament: filament.value,
      })
      clearPreview()
      await refreshDocument()
      await refreshMachine()
      note(t('log.presetsApplied'))
    })
  }

  function choosePrinter(name: string) {
    printer.value = name
    applyPresets()
  }

  function setSlot(slot: number, name: string) {
    if (!name) return
    void run(async () => {
      await shadowCall('filament.set', { slot, name })
      await refreshMachine()
      await refreshDocument()
      note(t('log.slotSet', { slot, name }))
    })
  }

  function setObjectFilament(id: number, filamentIndex: number) {
    void run(async () => {
      await shadowCall('object.set_filament', { id, filament: filamentIndex })
      note(t('log.objectFilament', { id, slot: filamentIndex }))
    })
  }

  // ---- settings ------------------------------------------------------------------------------

  async function loadSettings(kind: SettingsKind) {
    schemaKind.value = kind
    const loaded = await client.call<PresetSchema>('preset.schema', { kind })
    schema.value = loaded
    const values = await client.call<{ config: Record<string, unknown>; rev?: number; dirty?: string[] }>('config.get', {
      scope: 'preset',
      kind,
    })
    configValues.value = values.config
    if (typeof values.rev === 'number') knownRev.value = Math.max(knownRev.value, values.rev)
    dirtyKeys.value = new Set(values.dirty ?? [])
  }

  function switchSettings(kind: SettingsKind) {
    void run(async () => {
      await loadSettings(kind)
      note(t('log.settingsLoaded', { kind: t(`settings.kind.${kind}`), count: schema.value?.count ?? 0 }))
    })
  }

  /** One row changed. The write goes to the preset being edited, which is what makes a printer-only
   *  option (bed size, thumbnails) actually take effect. */
  function setOption(key: string, value: string | number | boolean) {
    void run(async () => {
      const out = await shadowCall<{ rev?: number }>('config.set', {
        scope: 'preset',
        kind: schemaKind.value,
        config: { [key]: value },
      })
      configValues.value = { ...configValues.value, [key]: value }
      dirtyKeys.value = new Set([...dirtyKeys.value, key])
      if (typeof out.rev === 'number') shadow.value = shadow.value ? { ...shadow.value, rev: out.rev } : shadow.value
      note(t('log.optionSet', { key, value: String(value) }))
    })
  }

  // ---- slicing -------------------------------------------------------------------------------

  function slice() {
    const doc = state.value
    if (!doc) return
    const out = outDir.value.trim()
    if (!out) {
      complain(t('err.outputDir'))
      return
    }
    busy.value = true
    idle.value = false
    error.value = ''
    percent.value = 0
    preview.value = null
    const rev = knownRev.value
    void (async () => {
      try {
        const started = await client.call<{ job: string; rev?: number }>('slice.start', {
          plates: [doc.current_plate],
          export: { dir: out, name: 'plate' },
          rev,
        })
        note(t('log.sliceStarted', { job: started.job }))
      } catch (e) {
        busy.value = false
        idle.value = true
        // -32009: the settings moved on since this page last looked. Reload them and say so, rather
        // than slicing with values the panel is not showing.
        if ((e as { code?: number })?.code === -32009) {
          note(t('log.shadowStale'))
          noticeWarning(t('notice.shadowStale'))
          shadow.value = await client.call<ShadowState>('shadow.state')
          knownRev.value = Math.max(knownRev.value, shadow.value.rev)
          await loadSettings(schemaKind.value)
          await refreshDocument()
        }
        fail(e)
      }
    })()
  }

  function cancel() {
    void run(async () => {
      await client.call('job.cancel', {})
      note(t('log.sliceCancelRequested'))
    })
  }

  async function afterJobDone(data: unknown) {
    const payload = data as { job?: string; ok?: boolean; error?: string }
    busy.value = false
    idle.value = true
    if (!payload.ok) {
      note(t('log.sliceFailed', { reason: payload.error ?? t('err.unknown') }))
      // A failed slice is a decision point, not news: the wx app shows a modal and so does this.
      openDialog(payload.error ?? t('err.unknown'), { level: 'error', title: t('notice.sliceFailed') })
      return
    }
    try {
      const result = await client.call<{ result: { files: { path: string; plate: number; size: number }[] } }>(
        'job.result',
        { job: payload.job },
      )
      gcodePath.value = result.result.files[0]?.path ?? ''
      note(t('log.sliceDone', { path: gcodePath.value }))
      noticeSuccess(t('notice.sliceDone', { path: gcodePath.value }))
      // Slicing is what makes the preview meaningful, so step into it the way the wx app does when
      // it switches to the Preview tab after a slice — and pick up the thumbnail the G-code now
      // carries.
      stage.value = 'preview'
      await showToolpath()
      await loadStatistics()
      await loadThumbnail()
    } catch (e) {
      fail(e)
    }
  }

  // ---- preview -------------------------------------------------------------------------------

  function clearPreview() {
    previewKind.value = 'none'
    preview.value = null
    toolpath.value = null
    seam.value = null
    overhangFaces.value = null
    supports.value = []
  }

  /** The Preview tab's default view in the wx app: the sliced toolpaths, coloured by extrusion role.
   *  This is the view the legend switches roles on and off in. */
  async function showToolpath() {
    const doc = state.value
    if (!doc) return
    previewBusy.value = true
    previewKind.value = 'toolpath'
    try {
      const full = await client.call<ToolpathPreview>('toolpath.preview', {})
      toolpath.value = full
      layerLimit.value = full.layer_count
      // Every role the slice produced starts visible: the wx legend opens with all colours on, and
      // a switch that starts everything hidden would show an empty plate after slicing.
      const visible: Record<number, boolean> = {}
      for (const role of full.roles) visible[role.id] = true
      roleVisible.value = visible
      note(t('log.toolpath', { layers: full.layer_count, roles: full.roles.length }))
    } catch (e) {
      fail(e)
    } finally {
      previewBusy.value = false
    }
  }

  function toggleRole(id: number) {
    roleVisible.value = { ...roleVisible.value, [id]: !roleVisible.value[id] }
  }

  /** The picture the G-code carries. The service hands back the PNG bytes as base64, so it needs no
   *  decoding and no second render of the plate. */
  async function loadThumbnail() {
    try {
      thumbnail.value = await client.call<GcodeThumbnail>('gcode.thumbnail', {})
      if (!thumbnail.value.found)
        note(t('log.noThumbnail', { reason: thumbnail.value.reason ?? t('err.unknown') }))
    } catch (e) {
      fail(e)
    }
  }

  /** The serial wait after a slice: the file is written, so the panel can say how long it will
   *  take, how much filament goes into it and how far the head travels. */
  async function loadStatistics() {
    try {
      statistics.value = await client.call<GcodeStatistics>('gcode.statistics', {})
    } catch (e) {
      fail(e)
    }
  }

  /** Entering the G-code view. The wx app has something on screen as soon as the tab is pressed,
   *  and a tab that shows an empty plate until you find a button reads as broken — so the toolpath,
   *  the statistics and the embedded picture are fetched here when the view is opened on a result
   *  that is already sliced. */
  async function enterPreview() {
    if (previewKind.value !== 'none' || previewBusy.value) return
    // A panel that was just opened has no local record of a slice, but the service may still hold
    // one from before the page was loaded; ask before declaring the view empty.
    if (!gcodePath.value) {
      try {
        const current = await client.call<{ path: string; exists: boolean }>('gcode.current', {})
        if (current.exists) gcodePath.value = current.path
      } catch {
        // A service too old to answer simply has nothing to restore.
      }
    }
    if (!gcodePath.value) {
      noticeInfo(t('preview.nogcode'))
      return
    }
    await showToolpath()
    await loadStatistics()
    if (!thumbnail.value) await loadThumbnail()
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
      note(t('log.layerPreview', { count: full.layer_count }))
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
      note(t('log.seam', { count: seam.value.count }))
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
      note(t('log.overhang', { count: total, angle: out.angle }))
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
      note(t('log.supports', { enforcers, blockers: out.volumes.length - enforcers }))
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
            payload.layer !== undefined
              ? t('phase.layer', { phase: payload.phase ?? '', layer: payload.layer })
              : (payload.phase ?? '')
        } else if (event === 'job_done') {
          void afterJobDone(data)
        } else if (event === 'arrange.done') {
          busy.value = false
          void refreshDocument()
          note(t('log.arranged'))
        } else if (event === 'shadow_changed') {
          void applyShadow(data as unknown as ShadowState)
        } else if (event === 'notice') {
          // The service can raise a message of its own — a background job, a long operation that
          // finished while nobody was looking. It goes into the same centre as everything else, so
          // there is one place that decides how a message looks.
          const payload = data as {
            level?: string
            key?: string
            title?: string
            message?: string
            params?: Record<string, string | number>
            dialog?: boolean
          }
          const level = (payload.level ?? 'info') as 'info' | 'success' | 'warning' | 'error'
          // The service names one of the shell's strings and fills it, so the message is translated
          // here with the rest of the interface; its own English sentence is the fallback for a
          // client that predates the key.
          const text = payload.key ? t(payload.key, payload.params ?? {}) : (payload.message ?? '')
          if (!text) return
          note(text)
          if (payload.dialog) openDialog(text, { level, title: payload.title ?? '' })
          else toast(level, text, { title: payload.title ?? '' })
        }
      },
      (open) => {
        connected.value = open
        if (!open) note(t('log.eventsClosed'))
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
    bedSvg,
    meshes,
    presets,
    plates,
    printer,
    process,
    filament,
    selected,
    gizmo,
    setGizmo,
    applyTransform,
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
    toolpath,
    roleVisible,
    thumbnail,
    statistics,
    seam,
    overhangFaces,
    supports,
    layerLimit,
    showTravel,
    previewBusy,
    printers,
    printerSelected: printer,
    slots,
    extruders,
    nozzles,
    schema,
    schemaKind,
    schemaQuery,
    configValues,
    plateName,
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
    addInstance,
    removeInstance,
    orient,
    split,
    layerRanges,
    refreshLayerRanges,
    setLayerHeight,
    clearLayerHeights,
    selectObject,
    menu,
    menuItems,
    openMenu,
    closeMenu,
    pickMenu,
    addPlate,
    selectPlate,
    duplicatePlate,
    removePlate,
    renamePlate,
    applyPresets,
    choosePrinter,
    setSlot,
    setObjectFilament,
    switchSettings,
    setOption,
    shadow,
    knownRev,
    dirtyKeys,
    savePresets,
    discardPresets,
    slice,
    cancel,
    clearPreview,
    enterPreview,
    showLayers,
    showToolpath,
    toggleRole,
    loadThumbnail,
    loadStatistics,
    showSeam,
    showOverhang,
    showSupports,
  }
}


