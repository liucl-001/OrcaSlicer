// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// The page's only route to the program: JSON-RPC over the one loopback HTTP service, plus its SSE
// stream. There is no postMessage bridge — the slicer, the shell and this page all speak the same
// protocol, so a page that works against the service works under the shell unchanged.
//
// Identity: the shell puts the session token in the webview's User-Agent, so a page never handles it
// in production. In development the token arrives as ?token= and is remembered for the session.

export type Json = null | boolean | number | string | Json[] | { [key: string]: Json }

export interface RpcError {
  code: number
  message: string
  data?: Json
}

export class RpcFailure extends Error {
  readonly code: number
  readonly data?: Json

  constructor(error: RpcError) {
    super(error.message)
    this.code = error.code
    this.data = error.data
  }
}

interface RpcReply<T> {
  jsonrpc: '2.0'
  id: string
  result?: T
  error?: RpcError
}

const TOKEN_KEY = 'slic3rw.token'

function resolveToken(): string {
  const fromUrl = new URLSearchParams(location.search).get('token')
  if (fromUrl) {
    sessionStorage.setItem(TOKEN_KEY, fromUrl)
    // Keep the token out of the address bar once it has been picked up.
    const url = new URL(location.href)
    url.searchParams.delete('token')
    history.replaceState(null, '', url.toString())
    return fromUrl
  }
  return sessionStorage.getItem(TOKEN_KEY) ?? ''
}

export class SlicerClient {
  private readonly base: string
  private readonly token: string
  private nextId = 1

  constructor(base = '') {
    this.base = base.replace(/\/$/, '')
    this.token = resolveToken()
  }

  private url(path: string): string {
    if (!this.token) return `${this.base}${path}`
    return `${this.base}${path}${path.includes('?') ? '&' : '?'}token=${encodeURIComponent(this.token)}`
  }

  async call<T = Json>(method: string, params: Record<string, unknown> = {}): Promise<T> {
    const id = String(this.nextId++)
    const reply = await fetch(this.url('/rpc'), {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        ...(this.token ? { Authorization: `Bearer ${this.token}` } : {}),
      },
      body: JSON.stringify({ jsonrpc: '2.0', id, method, params }),
    })
    if (!reply.ok) {
      const text = await reply.text()
      throw new Error(`${method}: HTTP ${reply.status} ${text}`)
    }
    const body = (await reply.json()) as RpcReply<T>
    if (body.error) throw new RpcFailure(body.error)
    return body.result as T
  }

  /** Subscribes to the service's event stream; returns the close function. */
  events(onEvent: (event: string, data: Json) => void, onState?: (open: boolean) => void): () => void {
    const source = new EventSource(this.url('/events'))
    source.onopen = () => onState?.(true)
    source.onerror = () => onState?.(false)
    const handler = (frame: MessageEvent) => {
      let data: Json = null
      try {
        data = JSON.parse(frame.data)
      } catch {
        data = frame.data
      }
      onEvent(frame.type, data)
    }
    // The service sends named events; EventSource needs one listener per name.
    for (const name of ['slice_progress', 'job_done', 'arrange.done', 'object_changed', 'plate_changed', 'shadow_changed', 'log'])
      source.addEventListener(name, handler as EventListener)
    return () => source.close()
  }
}

// ---- shapes returned by the service ------------------------------------------------------------

export interface BBox {
  min: [number, number, number]
  max: [number, number, number]
}

export interface DocumentState {
  plates: number
  current_plate: number
  objects: {
    id: number
    name: string
    volumes: number
    instances: number
    /** Where each copy of the object sits on the plate: libslic3r's own instance placement. */
    placements?: { x: number; y: number; z: number; rotation: number; scale: number }[]
    bbox: BBox
  }[]
  presets: { printer: string; process: string; filaments: string[] }
  project: string
}

export interface BedInfo {
  plate: number
  shape: [number, number][]
  printable_height: number
  /** The selected machine's preset name, written along the plate edge the way the wx bed does. */
  printer?: string
  model?: string
  /** Whether the machine has a vendor build-plate texture to fetch with `bed.texture`. */
  texture?: boolean
  origin: [number, number, number]
}

/** The vendor build-plate picture, handed over as the SVG the vendor shipped. */
export interface BedTexture {
  found: boolean
  path: string
  printer: string
  svg: string
}

export interface MeshInfo {
  id: number
  name: string
  vertices: number[]
  indices: number[]
  parts: { index: number; name: string; type: number; facets: number }[]
  bbox: BBox
}

/** One layer of the print. Each array holds flat segment endpoints — x1,y1,x2,y2 — so it can be
 *  handed to a Float32Array without a per-point object in between. */
export interface PreviewLayer {
  index: number
  layer_id: number
  z: number
  extrusion?: number[]
  support?: number[]
  travel?: number[]
}

export interface LayerPreview {
  layers: PreviewLayer[]
  layer_count: number
  from: number
  to: number
}

export interface PresetItem {
  name: string
  source: 'system' | 'user'
  selected: boolean
}

export type PresetLists = Record<'printer' | 'process' | 'filament', PresetItem[]>

export interface SeamPoint {
  x: number
  y: number
  z: number
  layer_id: number
  source: 'processor' | 'wall_start'
}

export interface SeamPreview {
  points: SeamPoint[]
  count: number
}

/** Overhanging facets per volume. The indices are facet ids inside that volume, so a caller that
 *  wants them against the merged mesh has to offset them by the facets of the volumes before. */
export interface OverhangPreview {
  angle: number
  faces: { object: number; volume: string; faces: number[] }[]
}

export interface PlateInfo {
  plate: number
  current: boolean
  objects: number
}

/** Support enforcer or blocker volumes, already in world coordinates. */
export interface SupportVolume {
  object: number
  role: 'enforcer' | 'blocker'
  vertices: number[]
  triangles: number[]
}

export interface SupportsPreview {
  volumes: SupportVolume[]
  result: { sliced: boolean; segments?: number; bbox?: BBox }
}

export interface JobStatus {
  job: string
  state: 'idle' | 'queued' | 'running' | 'done' | 'failed' | 'cancelled'
  phase?: string
  percent: number
  layer?: number
  error?: string
  /** Settings revision the job sliced with; compare with `ShadowState.rev` to tell whether the
   *  G-code in front of the user still matches the panel. */
  rev?: number
}

export interface JobResult {
  job: string
  rev?: number
  result?: { files: { path: string; plate: number; size: number }[] }
}

/** What the service has accepted but not written to a preset file: which machine, process and spools
 *  are selected, and the values changed on top of them. `rev` counts accepted changes; it is the
 *  number every panel and every slice quotes, so two views cannot quietly disagree. */
export interface ShadowState {
  rev: number
  dirty: boolean
  keys: number
  printer: string
  process: string
  filaments: string[]
  dirty_slots: { slot: number; keys: number }[]
}

/** A printer as the plate view needs it: enough to tell two machines apart and to draw their bed. */
export interface PrinterInfo {
  name: string
  model: string
  source: 'system' | 'user'
  selected: boolean
  bed: [number, number]
  printable_height: number
  nozzles: number[]
}

export interface PrintersList {
  printers: PrinterInfo[]
  selected: string
}

/** One filament slot. The colour is the one the plate will actually print with, which is why it often
 *  differs from the filament preset's own (empty) default. */
export interface FilamentSlot {
  index: number
  name: string
  type?: string
  colour?: string
  nozzle_temp?: number
  bed_temp?: number
  density?: number
  cost?: number
  spool_weight?: number
  source?: 'system' | 'user'
}

export interface FilamentSlots {
  slots: FilamentSlot[]
  extruders: number
  nozzles: number
}

/** One row of a settings page, straight from ConfigOptionDef in PrintConfig.cpp. */
export interface PresetOption {
  key: string
  label: string
  full_label?: string
  tooltip: string
  category: string
  sidetext: string
  type: string
  mode: number
  readonly: boolean
  min: number
  max: number
  default?: string
  enum_values?: string[]
  /** The words for those values, same order. English msgids, like the label and tooltip. */
  enum_labels?: string[]
}

export interface PresetSchema {
  kind: SettingsKind
  count: number
  options: PresetOption[]
}

export type SettingsKind = 'process' | 'filament' | 'printer'

/** The sliced toolpaths, split per layer and per extrusion role, the way the wx Preview legend
 *  splits its colours. Segments are flat x1,y1,x2,y2 like the layer preview. */
export interface ToolpathPreview {
  layers: { index: number; layer_id: number; z: number; roles: Record<string, number[]> }[]
  layer_count: number
  roles: { id: number; name: string }[]
}

/** The numbers the wx Preview tab prints: how long the print takes, how much filament it eats and
 *  how far the head travels. Read from the parsed G-code, so they describe the same file the
 *  toolpath is drawn from. */
export interface GcodeStatistics {
  time_seconds: number
  filament_length_mm: number
  filament_volume_mm3: number
  /** Present only when every used filament declares a density — a partial sum would be a wrong
   *  number, not a smaller one. */
  filament_weight_g?: number
  travel_mm: number
  per_extruder: { extruder: number; length_mm: number; volume_mm3: number; weight_g: number }[]
}

/** The PNG the G-code carries, already base64: it is a real PNG file, not a bitmap that needs
 *  re-encoding, so it goes straight into a data URI. */
export interface GcodeThumbnail {
  found: boolean
  width?: number
  height?: number
  declared_bytes?: number
  mime?: string
  base64?: string
  reason?: string
}
