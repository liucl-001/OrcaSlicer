<!-- Copyright (c) 2026 liucl
     slic3rw is licensed under Mulan PSL v2.
     You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
     See the LICENSE file in src/slic3rw for the full text. -->
<script setup lang="ts">
// The 3D view. It draws the bed, the objects and the layer paths the service returned, in the
// service's own coordinates: no scaling, no re-centring, no second opinion about where a part is.
import { onBeforeUnmount, onMounted, ref, watch } from 'vue'
import * as THREE from 'three'
import { TransformControls } from 'three/addons/controls/TransformControls.js'
import { ViewOrbit } from '../lib/view-orbit'
import type { BBox, BedInfo, LayerPreview, MeshInfo, SeamPreview, SupportVolume, ToolpathPreview } from '../lib/slicer'
import {
  bedOutline,
  bedPlate,
  frameBox,
  gridLines,
  layerPaths,
  meshGeometry,
  overhangGeometry,
  seamPoints,
  supportGeometry,
  toolpathPaths,
} from '../lib/scene'
import { roleStyle } from '../lib/roles'
import { viewCamera } from '../lib/view'
import type { ViewName } from '../lib/view'
import { controlMode, dragDelta, gizmoHandles } from '../lib/gizmo'
import type { GizmoMode, MeshPose, TransformDelta } from '../lib/gizmo'

const props = defineProps<{
  bed: BedInfo | null
  meshes: MeshInfo[]
  layers: LayerPreview | null
  /** The sliced toolpaths, drawn per extrusion role. Null unless the toolpath preview is on. */
  toolpath: ToolpathPreview | null
  /** Layers of the toolpath to draw; the layer slider drives it so a print builds up as it slides. */
  toolpathLimit: number
  /** Role id and visibility. A role the legend switched off is simply not built. */
  roleVisible: Record<number, boolean>
  seam: SeamPreview | null
  /** Facet indices into each object's merged mesh, keyed by object id. */
  overhang: Record<number, number[]> | null
  supports: SupportVolume[]
  showTravel: boolean
  /** The object the parameter panel is showing, painted brighter and outlined on the plate. */
  selected: number | null
  /** The grid can be switched off from the view bar, as it can in the wx canvas. */
  showGrid: boolean
  /** Which handle set the object gizmo shows: the wx manipulation gizmo in move, rotate or scale
   *  mode. Null hides it. */
  gizmo: GizmoMode
  /** The machine's vendor build-plate texture, as the SVG it ships as. Empty when the machine has
   *  none, in which case the plate keeps its plain surface and grid. */
  bedSvg?: string
  /** The G-code view draws the toolpath alone: the wx Preview tab hides the objects, because a
   *  solid model on top of the paths hides the very thing the tab exists to show. */
  hideObjects?: boolean
}>()

const emit = defineEmits<{
  (e: 'select', id: number | null): void
  /** Right click: the cursor position in client coordinates, and the object under it (null on empty
   *  canvas). */
  (e: 'menu', payload: { id: number | null; x: number; y: number }): void
  /** A finished drag on the gizmo, as an incremental change in the units the service takes: millimetres
   *  of translation, degrees around Z, a scale factor. */
  (e: 'transform', payload: TransformDelta): void
}>()

const host = ref<HTMLDivElement | null>(null)

let renderer: THREE.WebGLRenderer | null = null
let scene: THREE.Scene | null = null
let camera: THREE.PerspectiveCamera | null = null
let controls: ViewOrbit | null = null
let frame = 0
let frames = 0
let lastError = ''
let resizeObserver: ResizeObserver | null = null
/** The manipulation handles. Built on first use, hidden when nothing is selected or no mode is on. */
let gizmo: TransformControls | null = null
let gizmoRoot: THREE.Object3D | null = null
/** Where the dragged object sat when the drag began, so the drag itself can be measured afterwards. */
let dragFrom: MeshPose | null = null
/** True between the end of a handle drag and the end of the pointerup that ended it. */
let handleDragged = false
/** The handles sit on the object's centre, not on the mesh's origin: the mesh is built at the
 *  service's world coordinates, so its own origin is the plate corner, not the part. Dragging a
 *  proxy and applying its motion to the mesh keeps the handles where a person expects them and keeps
 *  the mesh the only thing that has to look right mid-drag. */
const proxy = new THREE.Object3D()
let proxyFrom: MeshPose | null = null

const bedGroup = new THREE.Group()
const objectGroup = new THREE.Group()
/** The outline of the selected object, in its own group so nothing else has to be rebuilt when the
 *  selection moves. */
const selectionGroup = new THREE.Group()
const layerGroup = new THREE.Group()
const toolpathGroup = new THREE.Group()
const markerGroup = new THREE.Group()
const gridGroup = new THREE.Group()

/** What the view is actually doing, published on the host element so it can be read from outside the
 *  page's module context (the DOM is visible to tooling, the component's own variables are not). */
function publishDiagnostics() {
  if (!host.value) return
  const round = (v: number) => Math.round(v * 10) / 10
  host.value.dataset.viewer = JSON.stringify({
    frames,

    error: lastError,
    camera: camera ? [round(camera.position.x), round(camera.position.y), round(camera.position.z)] : null,
    target: controls ? [round(controls.target.x), round(controls.target.y), round(controls.target.z)] : null,
    near: camera ? camera.near : null,
    far: camera ? camera.far : null,
    bed: bedGroup.children.length,
    selected: props.selected,
    selection: selectionGroup.children.map((child) => {
      const material = (child as THREE.LineSegments).material as THREE.LineBasicMaterial
      return material?.color ? material.color.getHexString() : ''
    }),
    objects: objectGroup.children.map((child) => {
      const mesh = child as THREE.Mesh
      const attribute = mesh.geometry?.getAttribute('position')
      mesh.geometry?.computeBoundingBox()
      const box = mesh.geometry?.boundingBox
      // Where the middle of this part sits on screen, in the 1000×1000 window coordinates the
      // automation surface addresses points with. It makes "click the part" verifiable instead of
      // guessed, and it is what a person sees.
      const screen = box && camera
        ? (() => {
            const rect = host.value?.getBoundingClientRect()
            if (!rect || !window.innerWidth || !window.innerHeight) return null
            const centre = box.getCenter(new THREE.Vector3())
            centre.x += mesh.position.x
            centre.y += mesh.position.y
            centre.z += mesh.position.z
            const p = centre.project(camera)
            const x = rect.left + (p.x + 1) / 2 * rect.width
            const y = rect.top + (1 - p.y) / 2 * rect.height
            return [round(x / window.innerWidth * 1000), round(y / window.innerHeight * 1000)]
          })()
        : null
      return {
        vertices: attribute ? attribute.count : -1,
        min: box ? [round(box.min.x), round(box.min.y), round(box.min.z)] : null,
        max: box ? [round(box.max.x), round(box.max.y), round(box.max.z)] : null,
        position: [round(mesh.position.x), round(mesh.position.y), round(mesh.position.z)],
        screen,
      }
    }),

    layers: layerGroup.children.length,
    toolpath: toolpathGroup.children.length,
    objectsVisible: objectGroup.visible,
    // Every group with its visibility, so a part showing up in the G-code view can be traced to the
    // group that drew it instead of guessed from the picture.
    groups: {
      bed: [bedGroup.visible, bedGroup.children.length],
      objects: [objectGroup.visible, objectGroup.children.length],
      selection: [selectionGroup.visible, selectionGroup.children.length],
      layers: [layerGroup.visible, layerGroup.children.length],
      toolpath: [toolpathGroup.visible, toolpathGroup.children.length],
      markers: [markerGroup.visible, markerGroup.children.length],
      grid: [gridGroup.visible, gridGroup.children.length],
    },
    gizmo: gizmo
      ? {
          mode: props.gizmo,
          attached: proxy.parent != null,
          proxy: [round(proxy.position.x), round(proxy.position.y), round(proxy.position.z)],
          centre: camera
            ? (() => {
                const p = proxy.position.clone().project(camera)
                return [round(((p.x + 1) / 2) * (host.value?.clientWidth ?? 0)), round(((1 - p.y) / 2) * (host.value?.clientHeight ?? 0))]
              })()
            : null,
        }
      : null,
    markers: markerGroup.children.map((child) => {
      const geometry = (child as THREE.Mesh | THREE.Points).geometry as THREE.BufferGeometry
      return { kind: child.type, vertices: geometry.getAttribute('position')?.count ?? 0 }
    }),
  })
}

function disposeGroup(group: THREE.Group) {
  for (const child of [...group.children]) {
    group.remove(child)
    const mesh = child as THREE.Mesh | THREE.LineSegments
    mesh.geometry?.dispose()
    const material = mesh.material as THREE.Material | THREE.Material[] | undefined
    if (Array.isArray(material)) material.forEach((m) => m.dispose())
    else material?.dispose()
  }
}

/** The grid belongs to the bed, not to the room: the wx app paints it on the bed surface, so it is
 *  clamped to the bed footprint and sits a hair above the plate instead of spreading underneath it
 *  (a bigger plane below reads as a second floor and makes the plate look like it floats). */
function buildGrid(bed: BedInfo | null) {
  disposeGroup(gridGroup)
  const width = bed ? bed.shape.reduce((m, p) => Math.max(m, p[0]), 0) : 200
  const depth = bed ? bed.shape.reduce((m, p) => Math.max(m, p[1]), 0) : 200
  const geometry = new THREE.BufferGeometry()
  geometry.setAttribute('position', new THREE.BufferAttribute(gridLines(width, depth), 3))
  // Light enough to read on the frosted surface, thin enough not to compete with the models.
  gridGroup.add(
    new THREE.LineSegments(
      geometry,
      new THREE.LineBasicMaterial({ color: 0xb6c8e0, transparent: true, opacity: 0.55 }),
    ),
  )
  // Between the plate (-0.2) and the outline (0): visible on the plate, hidden by nothing.
  gridGroup.position.z = -0.1
}

/** The plate surface, painted once into a canvas and worn as a texture: a frosted sheet with a fine
 *  grain and a debossed border, then the vendor's own build-plate picture drawn on top of it.
 *
 *  Two things shape this. A flat colour with a grid on it reads as a piece of virtual space, not as a
 *  sheet of PEI or glass, which is why the grain is there at all. And WebView2 refuses to upload an
 *  SVG image straight to WebGL ("texSubImage2D: bad image data") while a canvas is a source it always
 *  accepts — so the SVG is drawn into the canvas and the canvas becomes the texture. The surface is
 *  painted before the picture arrives, so the plate is never left without a material. */
function bedTexture(svg: string): THREE.Texture | null {
  const size = 512
  const canvas = document.createElement('canvas')
  canvas.width = size
  canvas.height = size
  const context = canvas.getContext('2d')
  if (!context) return null

  // A sheet lit from the front: slightly darker at the back edge, so the plate has a direction.
  const gradient = context.createLinearGradient(0, 0, 0, size)
  gradient.addColorStop(0, '#5d6c82')
  gradient.addColorStop(1, '#77869c')
  context.fillStyle = gradient
  context.fillRect(0, 0, size, size)

  // Frosted grain. Fine and low-contrast on purpose: coarse noise reads as dirt, and the point is
  // only that the surface is not mathematically flat.
  const speckle = context.getImageData(0, 0, size, size)
  const pixels = speckle.data
  let seed = 20260101
  for (let i = 0; i < pixels.length; i += 4) {
    // Deterministic xorshift, so the same plate looks the same on every reload and in every shot.
    seed ^= seed << 13
    seed ^= seed >>> 17
    seed ^= seed << 5
    const grain = ((seed >>> 0) % 17) - 8
    pixels[i] = Math.min(255, Math.max(0, pixels[i] + grain))
    pixels[i + 1] = Math.min(255, Math.max(0, pixels[i + 1] + grain))
    pixels[i + 2] = Math.min(255, Math.max(0, pixels[i + 2] + grain))
  }
  context.putImageData(speckle, 0, 0)

  // The plate's own edge, a hair inside the outline the scene draws.
  context.strokeStyle = 'rgba(226,236,250,0.28)'
  context.lineWidth = 3
  context.strokeRect(6, 6, size - 12, size - 12)

  const texture = new THREE.CanvasTexture(canvas)
  texture.colorSpace = THREE.SRGBColorSpace
  texture.anisotropy = 8

  if (svg.trim()) {
    const image = new Image()
    image.onload = () => {
      // Drawn over the grain, not instead of it: a vendor picture is mostly transparent, and the
      // sheet underneath is what makes it read as printed on the plate.
      context.drawImage(image, 0, 0, size, size)
      texture.needsUpdate = true
    }
    image.src = `data:image/svg+xml;charset=utf-8,${encodeURIComponent(svg)}`
  }
  return texture
}

/** The machine's name written along the front edge of the plate. Drawn into a canvas: no font file,
 *  no second request, and the text stays a label on the bed instead of an object in the scene that
 *  picking could hit. */
function bedLabel(name: string): THREE.Texture | null {
  const text = name.trim()
  if (!text) return null
  const canvas = document.createElement('canvas')
  canvas.width = 1024
  canvas.height = 96
  const context = canvas.getContext('2d')
  if (!context) return null

  context.clearRect(0, 0, canvas.width, canvas.height)
  // The name is mirrored as it is drawn, not by turning the plane: the plate lies flat with its
  // texture facing up, and the default view looks along +Y, so the quad shows the texture
  // left-to-right reversed. Flipping the drawing keeps the plane a plain plate-facing quad and the
  // name readable, where rotating the quad would also turn the letters upside down.
  context.translate(canvas.width, 0)
  context.scale(-1, 1)
  context.textAlign = 'center'
  context.textBaseline = 'middle'
  context.fillStyle = 'rgba(232,241,255,0.78)'
  // Shrink to fit: preset names are long ("Creality Ender-3 V3 SE 0.2 nozzle") and a fixed size
  // either spills past the plate or leaves a short name tiny.
  let size = 46
  context.font = `600 ${size}px "Segoe UI", "Microsoft YaHei", sans-serif`
  while (size > 18 && context.measureText(text).width > canvas.width - 40) {
    size -= 2
    context.font = `600 ${size}px "Segoe UI", "Microsoft YaHei", sans-serif`
  }
  context.fillText(text, canvas.width / 2, canvas.height / 2)

  const texture = new THREE.CanvasTexture(canvas)
  texture.colorSpace = THREE.SRGBColorSpace
  texture.anisotropy = 8
  return texture
}

function buildBed(bed: BedInfo | null) {
  disposeGroup(bedGroup)
  if (!bed) return

  const xs = bed.shape.map((p) => p[0])
  const ys = bed.shape.map((p) => p[1])
  const minX = Math.min(...xs)
  const maxX = Math.max(...xs)
  const minY = Math.min(...ys)
  const plateWidth = maxX - minX

  // The plate wears its surface texture whether or not the vendor shipped a picture: the sheet is
  // what the models sit on, and a flat fill reads as empty space.
  const texture = bedTexture(props.bedSvg ?? '')
  const surface = new THREE.Mesh(
    bedPlate(bed),
    new THREE.MeshStandardMaterial({
      color: 0xffffff,
      map: texture,
      metalness: 0.04,
      roughness: 0.92,
      side: THREE.DoubleSide,
    }),
  )
  surface.position.z = -0.2
  bedGroup.add(surface)
  bedGroup.add(new THREE.Line(bedOutline(bed), new THREE.LineBasicMaterial({ color: 0x8aa6cc })))

  const label = bed.printer ? bedLabel(bed.printer) : null
  if (label) {
    const width = plateWidth * 0.6
    const height = (width * 96) / 1024
    const text = new THREE.Mesh(
      new THREE.PlaneGeometry(width, height),
      new THREE.MeshBasicMaterial({ map: label, transparent: true, depthWrite: false }),
    )
    // Just inside the front edge, lying flat on the plate.
    text.position.set((minX + maxX) / 2, minY + height * 1.6, -0.15)
    bedGroup.add(text)
  }
}

function buildObjects(meshes: MeshInfo[]) {
  disposeGroup(objectGroup)
  for (const mesh of meshes) {
    const geometry = meshGeometry(mesh)
    const material = new THREE.MeshStandardMaterial({
      color: 0xf0a23c,
      metalness: 0.05,
      roughness: 0.65,
      flatShading: true,
    })
    const object = new THREE.Mesh(geometry, material)
    object.name = `object-${mesh.id}`
    objectGroup.add(object)
  }
  paintSelection()
}

/** Selected object: a brighter body and a box drawn round it, which is how the wx canvas marks the
 *  part the parameter panel is editing. A box rather than an edge outline on purpose: EdgesGeometry
 *  on a tessellated model draws every facet boundary, which reads as noise, and costs a rebuild of
 *  the whole edge set each time the selection moves. */
function paintSelection() {
  for (const child of objectGroup.children) {
    const mesh = child as THREE.Mesh
    const id = Number(mesh.name.replace('object-', ''))
    const material = mesh.material as THREE.MeshStandardMaterial
    const active = id === props.selected
    material.emissive.set(active ? 0x552e00 : 0x000000)
  }
  disposeGroup(selectionGroup)
  const picked = objectGroup.children.find((child) => child.name === `object-${props.selected}`) as
    | THREE.Mesh
    | undefined
  if (!picked) return
  const box = new THREE.Box3().setFromObject(picked)
  // Grow it a hair so the box does not fight with the surface it wraps.
  box.expandByScalar(0.4)
  selectionGroup.add(new THREE.Box3Helper(box, 0xffd79a))
}

/** The object under the cursor, or null on empty canvas. Raycasting against the object group is what
 *  the wx canvas does with its own picker; the mesh name carries the id the service uses. */
const raycaster = new THREE.Raycaster()
const cursor = new THREE.Vector2()

function pick(clientX: number, clientY: number): number | null {
  if (!renderer || !camera) return null
  const rect = renderer.domElement.getBoundingClientRect()
  if (rect.width === 0 || rect.height === 0) return null
  cursor.x = ((clientX - rect.left) / rect.width) * 2 - 1
  cursor.y = -((clientY - rect.top) / rect.height) * 2 + 1
  raycaster.setFromCamera(cursor, camera)
  const hit = raycaster.intersectObjects(objectGroup.children, false)[0]
  if (!hit) return null
  const id = Number(hit.object.name.replace('object-', ''))
  return Number.isFinite(id) ? id : null
}

/** A press that turns into a drag orbits the camera and must not select anything, so the click is
 *  measured against where the press landed; 5 px covers a shaky hand. */
let pressed: { x: number; y: number } | null = null

/** Sliding the part itself across the plate.
 *
 *  The wx canvas lets you grab a selected object and drag it, which is the move people reach for
 *  first; handles are for the exact placement afterwards. Only move mode slides the body — rotating
 *  and scaling from a body drag would be a gesture nobody can aim. */
let sliding: {
  mesh: THREE.Mesh
  /** The horizontal plane at the part's own bottom, so a drag keeps it on the plate. */
  plane: THREE.Plane
  grab: THREE.Vector3
  moved: THREE.Vector3
} | null = null

/** Where the cursor is on a plane, in world coordinates. */
function pointOnPlane(clientX: number, clientY: number, plane: THREE.Plane): THREE.Vector3 | null {
  if (!renderer || !camera) return null
  const rect = renderer.domElement.getBoundingClientRect()
  if (rect.width === 0 || rect.height === 0) return null
  cursor.x = ((clientX - rect.left) / rect.width) * 2 - 1
  cursor.y = -((clientY - rect.top) / rect.height) * 2 + 1
  raycaster.setFromCamera(cursor, camera)
  const point = new THREE.Vector3()
  return raycaster.ray.intersectPlane(plane, point) ? point : null
}

/** Where a right press started, so a pan that ends off the object does not also open the menu.
 *  The wx canvas behaves the same way: right-drag pans, right-click (without moving) asks for the
 *  menu. */
let rightPress: { x: number; y: number } | null = null

function onPointerDown(event: PointerEvent) {
  if (event.button === 2) {
    rightPress = { x: event.clientX, y: event.clientY }
    return
  }
  if (event.button !== 0) return
  pressed = { x: event.clientX, y: event.clientY }

  if (props.selected === null) return
  // Grabbing the body always slides it, whatever handle mode is on — the same as the wx canvas,
  // where the handles are for exact numbers and the body is dragged directly. Turning the body drag
  // into a rotate or scale would be a gesture nobody can aim.
  if (pick(event.clientX, event.clientY) !== props.selected) return
  const mesh = selectedMesh()
  if (!mesh) return
  const bottom = new THREE.Box3().setFromObject(mesh).min.z
  const plane = new THREE.Plane(new THREE.Vector3(0, 0, 1), -bottom)
  const grab = pointOnPlane(event.clientX, event.clientY, plane)
  if (!grab) return
  sliding = { mesh, plane, grab, moved: new THREE.Vector3() }
  // The camera must not orbit while the part is being dragged: one press, one meaning. It is switched
  // back on in finishSlide, and the pointerdown listener runs in the capture phase so the controls
  // never see this press at all.
  if (controls) controls.enabled = false
  // Capture the pointer: a release outside the canvas still arrives here. Without this the slide
  // never ends — the part keeps following the cursor and the orbit stays disabled, which is exactly
  // how "the camera stopped working and the model chases the mouse" happens.
  try {
    host.value?.setPointerCapture(event.pointerId)
  } catch {
    // A pointer that cannot be captured (a synthetic event in a test) still works through the
    // window-level release listener below.
  }
}

function onPointerMove(event: PointerEvent) {
  if (!sliding) return
  // Belt and braces: if the button is no longer down, the slide is over even when no release event
  // reached us. Nothing may move the part while the mouse button is up.
  if ((event.buttons & 1) === 0) {
    finishSlide(true)
    return
  }
  const point = pointOnPlane(event.clientX, event.clientY, sliding.plane)
  if (!point) return
  sliding.moved.set(point.x - sliding.grab.x, point.y - sliding.grab.y, 0)
  sliding.mesh.position.copy(sliding.moved)
  // The selection box is a separate group, so it has to be carried along by hand.
  selectionGroup.position.copy(sliding.moved)
}

/** End a slide. `commit` sends the measured move to the service; a cancelled pointer rolls the mesh
 *  back instead. Either way the camera comes back on. */
function finishSlide(commit: boolean) {
  if (!sliding) return
  const moved = sliding.moved.clone()
  sliding = null
  // The camera comes back on whatever the outcome: a slide that kept it off would leave the view
  // undraggable until something else happened to enable it again.
  if (controls) controls.enabled = true
  selectionGroup.position.set(0, 0, 0)
  pressed = null
  if (!commit) {
    const mesh = selectedMesh()
    if (mesh) mesh.position.set(0, 0, 0)
    return
  }
  const delta = dragDelta(
    'move',
    { position: [0, 0, 0], rotationZ: 0, scale: 1 },
    { position: [moved.x, moved.y, 0], rotationZ: 0, scale: 1 },
  )
  if (delta) emit('transform', delta)
  // A slide ends with a pointerup, and the click that follows it must not re-pick.
  handleDragged = true
  setTimeout(() => { handleDragged = false }, 0)
}

function onPointerUp(event: PointerEvent) {
  if (sliding) {
    try {
      host.value?.releasePointerCapture(event.pointerId)
    } catch {
      // Already released, or never captured.
    }
    finishSlide(true)
    return
  }
  if (event.button === 2) {
    // The context menu is opened on release, not on the `contextmenu` event: that event fires the
    // instant the button goes down on Windows, which covered the canvas with a menu before a right
    // drag could pan it. A release that stayed put is a click and asks for the menu; one that moved
    // was a pan and must not.
    const start = rightPress
    rightPress = null
    if (!start || Math.hypot(event.clientX - start.x, event.clientY - start.y) > 4) return
    emit('menu', { id: pick(event.clientX, event.clientY), x: event.clientX, y: event.clientY })
    return
  }
  if (event.button !== 0 || !pressed) return
  const moved = Math.hypot(event.clientX - pressed.x, event.clientY - pressed.y)
  pressed = null
  // A handle drag ends with a pointerup too, and TransformControls has already cleared its own flag
  // by then: this one stays up until the current event has been dispatched, so releasing a handle
  // does not also re-run the pick and move the selection.
  if (moved > 5 || handleDragged) return
  emit('select', pick(event.clientX, event.clientY))
}

/** A pointer taken away (touch cancelled, the window lost focus): end the slide without committing. */
function onPointerCancel() {
  if (sliding) finishSlide(false)
  pressed = null
  rightPress = null
}

/** Only suppresses the system menu. The app's own menu is opened on pointer release (see
 *  onPointerUp), because this event arrives with the button press on Windows and would otherwise
 *  pre-empt every right drag. */
function onContextMenu(event: MouseEvent) {
  event.preventDefault()
}

function buildLayers(preview: LayerPreview | null, showTravel: boolean) {
  disposeGroup(layerGroup)
  if (!preview) return
  const paths = layerPaths(preview)
  layerGroup.add(new THREE.LineSegments(paths.extrusion, new THREE.LineBasicMaterial({ color: 0x54c1ff })))
  layerGroup.add(new THREE.LineSegments(paths.support, new THREE.LineBasicMaterial({ color: 0x9b7bff })))
  if (showTravel)
    layerGroup.add(
      new THREE.LineSegments(paths.travel, new THREE.LineBasicMaterial({ color: 0x4a4a4a, transparent: true, opacity: 0.5 })),
    )
}

/** One line group per extrusion role, coloured the way the legend colours it. Rebuilding the whole
 *  group on every toggle is fine: the geometries are a few hundred thousand floats, not millions, and
 *  an incremental update would have to track which role changed. */
function buildToolpath(
  preview: ToolpathPreview | null,
  limit: number,
  visible: Record<number, boolean>,
) {
  disposeGroup(toolpathGroup)
  if (!preview) return
  for (const part of toolpathPaths(preview, limit, visible)) {
    const role = preview.roles.find((r) => r.id === part.id)
    const style = roleStyle(role?.name ?? String(part.id), part.id)
    toolpathGroup.add(new THREE.LineSegments(part.geometry, new THREE.LineBasicMaterial({ color: style.colour })))
  }
}

/** Seam markers, overhang facets and support volumes ride in their own group so switching previews
 *  cannot leave a stale overlay behind. */
function buildMarkers(
  seam: SeamPreview | null,
  overhang: Record<number, number[]> | null,
  supports: SupportVolume[],
  meshes: MeshInfo[],
) {
  disposeGroup(markerGroup)
  if (seam && seam.points.length) {
    markerGroup.add(
      new THREE.Points(
        seamPoints(seam),
        new THREE.PointsMaterial({ color: 0xff6b6b, size: 4, sizeAttenuation: false }),
      ),
    )
  }
  for (const volume of supports) {
    markerGroup.add(
      new THREE.Mesh(
        supportGeometry(volume),
        new THREE.MeshBasicMaterial({
          color: volume.role === 'enforcer' ? 0x54d38a : 0xe0703c,
          side: THREE.DoubleSide,
          transparent: true,
          opacity: 0.35,
          depthWrite: false,
        }),
      ),
    )
  }
  if (!overhang) return
  for (const mesh of meshes) {
    const facets = overhang[mesh.id]
    if (!facets?.length) continue
    markerGroup.add(
      new THREE.Mesh(
        overhangGeometry(mesh, facets),
        new THREE.MeshBasicMaterial({
          color: 0xff4d4d,
          side: THREE.DoubleSide,
          // Overhang facets face downwards, so from a normal above-the-plate view they sit behind the
          // object that owns them. Drawing them through the mesh is what makes the mark visible
          // without asking the user to orbit underneath first.
          depthTest: false,
          transparent: true,
          opacity: 0.9,
        }),
      ),
    )
  }
}

function fit() {
  if (!camera || !controls) return
  const bedBox: BBox = {
    min: [0, 0, 0],
    max: [
      props.bed?.shape.reduce((m, p) => Math.max(m, p[0]), 0) ?? 200,
      props.bed?.shape.reduce((m, p) => Math.max(m, p[1]), 0) ?? 200,
      0,
    ],
  }
  // Frame the plate, not the parts and not the full build volume: a slicer opens looking at the
  // whole bed, and framing the tallest possible print would shrink the plate to a stamp.
  const framed = frameBox(bedBox, camera.fov, camera.aspect)
  // Aim slightly above the surface so the bed sits low in the view and there is room for the model.
  const lift = (props.bed?.printable_height ?? 200) * 0.12
  camera.position.copy(framed.position)
  camera.position.z += lift
  camera.near = framed.near
  camera.far = framed.far
  camera.updateProjectionMatrix()
  controls.target.copy(framed.target)
  controls.target.z += lift
  controls.update()
}

/** The box the views frame: the selected object when there is one, the plate otherwise. */
function framedBox(): BBox {
  const picked =
    props.selected === null
      ? undefined
      : objectGroup.children.find((child) => child.name === `object-${props.selected}`)
  if (picked) {
    const box = new THREE.Box3().setFromObject(picked)
    return {
      min: [box.min.x, box.min.y, box.min.z],
      max: [box.max.x, box.max.y, box.max.z],
    }
  }
  return {
    min: [0, 0, 0],
    max: [
      props.bed?.shape.reduce((m, p) => Math.max(m, p[0]), 0) ?? 200,
      props.bed?.shape.reduce((m, p) => Math.max(m, p[1]), 0) ?? 200,
      0,
    ],
  }
}

/** Jump to a named view — the six axis directions and the three-quarter one — of whatever is framed.
 *  Same distance as orbiting would use, so switching views never changes how big the part looks. */
function view(name: ViewName) {
  if (!camera || !controls) return
  const pose = viewCamera(name, framedBox(), camera.fov, camera.aspect)
  camera.up.set(pose.up[0], pose.up[1], pose.up[2])
  camera.position.set(pose.position[0], pose.position[1], pose.position[2])
  const distance = camera.position.distanceTo(new THREE.Vector3(...pose.target))
  camera.near = Math.max(distance / 100, 0.2)
  camera.far = distance * 8
  camera.updateProjectionMatrix()
  controls.target.set(pose.target[0], pose.target[1], pose.target[2])
  controls.update()
}

/** The mesh the params panel is showing, when it is on this plate. */
function selectedMesh(): THREE.Mesh | null {
  if (props.selected === null) return null
  return (objectGroup.children.find((child) => child.name === `object-${props.selected}`)
    ?? null) as THREE.Mesh | null
}

/** Build the handles once. three has moved the helper onto its own object across versions: newer
 *  builds hand it back from getHelper(), older ones are the helper. */
function ensureGizmo() {
  if (gizmo || !scene || !camera || !host.value) return
  gizmo = new TransformControls(camera, host.value)
  // The wx gizmo handles are chunky enough to hit without aiming; three's default is slender.
  gizmo.setSize(1.4)
  const maybeHelper = gizmo as unknown as { getHelper?: () => THREE.Object3D }
  gizmoRoot = maybeHelper.getHelper ? maybeHelper.getHelper() : (gizmo as unknown as THREE.Object3D)
  gizmoRoot.visible = false
  scene.add(gizmoRoot)

  gizmo.addEventListener('dragging-changed', (event) => {
    const dragging = (event as unknown as { value: boolean }).value
    // A handle drag owns the pointer for as long as it lasts; the view must not orbit underneath it.
    if (controls) controls.enabled = !dragging
    if (dragging) beginDrag()
    else {
      finishDrag()
      handleDragged = true
      setTimeout(() => { handleDragged = false }, 0)
    }
  })
  gizmo.addEventListener('objectChange', previewDrag)
}

function beginDrag() {
  const mesh = selectedMesh()
  if (!mesh) return
  proxyFrom = {
    position: [proxy.position.x, proxy.position.y, proxy.position.z],
    rotationZ: proxy.rotation.z,
    scale: proxy.scale.x,
  }
  dragFrom = {
    position: [mesh.position.x, mesh.position.y, mesh.position.z],
    rotationZ: mesh.rotation.z,
    scale: mesh.scale.x,
  }
}

/** Mid-drag preview: the handles measure the drag, the mesh shows it. Nothing is sent until the
 *  pointer is released. */
function previewDrag() {
  const mesh = selectedMesh()
  const from = proxyFrom
  if (!mesh || !from) return
  mesh.position.set(proxy.position.x - from.position[0], proxy.position.y - from.position[1], proxy.position.z - from.position[2])
  mesh.rotation.z = proxy.rotation.z - from.rotationZ
  mesh.scale.setScalar(from.scale === 0 ? 1 : proxy.scale.x / from.scale)
}

/** Measure the drag, put the mesh back where the service thinks it is, and let the shell turn the
 *  measurement into an `object.transform` call. The mesh is never the source of truth: the next
 *  document refresh rebuilds it from the service's geometry. */
function finishDrag() {
  const mesh = selectedMesh()
  const from = proxyFrom
  const meshFrom = dragFrom
  proxyFrom = null
  dragFrom = null
  if (!mesh || !from || !meshFrom || !props.gizmo) return

  const delta = dragDelta(props.gizmo, from, {
    position: [proxy.position.x, proxy.position.y, proxy.position.z],
    rotationZ: proxy.rotation.z,
    scale: proxy.scale.x,
  })

  mesh.position.set(...meshFrom.position)
  mesh.rotation.z = meshFrom.rotationZ
  mesh.scale.setScalar(meshFrom.scale)
  proxy.position.set(...from.position)
  proxy.rotation.z = from.rotationZ
  proxy.scale.setScalar(from.scale)

  if (delta) emit('transform', delta)
}

/** Show the handles on the selected object in the current mode, or hide them. Called when the
 *  selection changes, when the mode changes, and after the objects are rebuilt. */
function syncGizmo() {
  if (!gizmo) return
  const mesh = selectedMesh()
  const mode = props.gizmo
  if (!mesh || !mode || !gizmoRoot) {
    gizmo.detach()
    if (gizmoRoot) gizmoRoot.visible = false
    return
  }
  const handles = gizmoHandles(mode)
  gizmo.setMode(controlMode(mode))
  gizmo.setSpace(handles.space)
  gizmo.showX = handles.showX
  gizmo.showY = handles.showY
  gizmo.showZ = handles.showZ

  const centre = new THREE.Box3().setFromObject(mesh).getCenter(new THREE.Vector3())
  proxy.position.copy(centre)
  proxy.rotation.set(0, 0, 0)
  proxy.scale.set(1, 1, 1)

  gizmo.attach(proxy)
  gizmoRoot.visible = true
}

function resize() {
  if (!renderer || !camera || !host.value) return
  const width = host.value.clientWidth
  const height = host.value.clientHeight
  if (width === 0 || height === 0) return
  renderer.setSize(width, height, false)
  camera.aspect = width / height
  camera.updateProjectionMatrix()
}

onMounted(() => {
  if (!host.value) return
  scene = new THREE.Scene()
  scene.background = new THREE.Color(0x14171c)
  scene.add(bedGroup, objectGroup, selectionGroup, layerGroup, toolpathGroup, markerGroup, gridGroup)
  // The handle proxy has to be in the graph before TransformControls can attach to it: three refuses
  // to drive an object it cannot find in the scene, and the refusal is one console error per frame.
  scene.add(proxy)

  scene.add(new THREE.AmbientLight(0xffffff, 1.2))
  const key = new THREE.DirectionalLight(0xffffff, 2.0)
  key.position.set(120, -160, 220)
  scene.add(key)
  const fill = new THREE.DirectionalLight(0xc2d4ea, 0.7)
  fill.position.set(-160, 120, 80)
  scene.add(fill)

  camera = new THREE.PerspectiveCamera(45, 1, 0.5, 5000)
  // The slicer's world is Z-up, and three.js defaults to Y-up. Setting it here, before the controls
  // are constructed, is what keeps the plate flat and the orbit behaving like a slicer instead of a
  // wall the model is stuck to.
  camera.up.set(0, 0, 1)
  renderer = new THREE.WebGLRenderer({ antialias: true })
  renderer.setPixelRatio(window.devicePixelRatio)
  host.value.appendChild(renderer.domElement)

  controls = new ViewOrbit(camera, renderer.domElement)
  // The buttons are the wx canvas's: the left one orbits, the right and middle ones pan, and
  // dragging a picked part moves the part instead of the camera. A press that lands on a transform
  // handle belongs to the handle. See lib/view-orbit.ts for why this is not three's OrbitControls.
  controls.blockedByGizmo = () => gizmo?.axis != null
  ensureGizmo()

  // Pick and menu live on the host element: the canvas can be recreated by the renderer, the div
  // cannot, so the listeners never outlive what they are attached to.
  //
  // `pointerdown` runs in the capture phase on purpose. The view controls listen on the canvas, which
  // is a child of this host, so a bubbling listener here would run *after* they had already begun an
  // orbit and the press would both move the part and turn the camera.
  host.value.addEventListener('pointerdown', onPointerDown, true)
  host.value.addEventListener('pointermove', onPointerMove)
  host.value.addEventListener('pointerup', onPointerUp)
  host.value.addEventListener('pointercancel', onPointerCancel)
  host.value.addEventListener('contextmenu', onContextMenu)
  // A release outside the canvas (or one the webview swallows) must still end a slide, or the camera
  // stays locked and the part keeps following the cursor.
  window.addEventListener('pointerup', onPointerUp)
  window.addEventListener('pointercancel', onPointerCancel)

  resizeObserver = new ResizeObserver(resize)
  resizeObserver.observe(host.value)
  resize()
  fit()

  const loop = () => {
    frame = requestAnimationFrame(loop)
    controls?.update()
    if (renderer && scene && camera) {
      try {
        renderer.render(scene, camera)
      } catch (e) {
        lastError = String((e as Error)?.message ?? e)
      }
    }
    frames++
    if (frames % 30 === 0) publishDiagnostics()
  }
  loop()
})

onBeforeUnmount(() => {
  cancelAnimationFrame(frame)
  resizeObserver?.disconnect()
  gizmo?.detach()
  gizmo?.dispose()
  gizmo = null
  gizmoRoot = null
  controls?.dispose()
  host.value?.removeEventListener('pointerdown', onPointerDown, true)
  host.value?.removeEventListener('pointermove', onPointerMove)
  host.value?.removeEventListener('pointerup', onPointerUp)
  host.value?.removeEventListener('pointercancel', onPointerCancel)
  host.value?.removeEventListener('contextmenu', onContextMenu)
  window.removeEventListener('pointerup', onPointerUp)
  window.removeEventListener('pointercancel', onPointerCancel)
  disposeGroup(bedGroup)
  disposeGroup(objectGroup)
  disposeGroup(selectionGroup)
  disposeGroup(layerGroup)
  disposeGroup(toolpathGroup)
  disposeGroup(markerGroup)
  renderer?.dispose()
  renderer?.domElement.remove()
  renderer = null
  scene = null
})

watch(() => [props.bed, props.bedSvg] as const, ([bed]) => { buildBed(bed); buildGrid(bed); fit() }, { immediate: true })
// Refit only when the set of objects changes. Selecting a part, moving it, or a state refresh that
// repeats the same objects must leave the camera where the user put it — the wx canvas never jumps
// back to a default view because you clicked something.
let lastObjectKey = ''
watch(() => props.meshes, (meshes) => {
  buildObjects(meshes)
  const key = meshes.map((mesh) => mesh.id).join(',')
  if (key !== lastObjectKey) {
    lastObjectKey = key
    fit()
  }
  syncGizmo()
}, { deep: false })
watch(() => [props.layers, props.showTravel] as const, ([layers, travel]) => buildLayers(layers, travel))
watch(
  () => [props.toolpath, props.toolpathLimit, props.roleVisible] as const,
  ([toolpath, limit, visible]) => buildToolpath(toolpath, limit, visible),
  { deep: true },
)
watch(
  () => [props.seam, props.overhang, props.supports, props.meshes] as const,
  ([seam, overhang, supports, meshes]) => buildMarkers(seam, overhang, supports, meshes),
)
watch(() => props.selected, () => { paintSelection(); syncGizmo() })
watch(() => props.gizmo, syncGizmo)
watch(() => props.showGrid, (on) => { gridGroup.visible = on }, { immediate: true })
watch(() => props.hideObjects, (hide) => { objectGroup.visible = !hide }, { immediate: true })

// The view buttons and the keyboard both drive the camera from outside.
defineExpose({ fit, view })
</script>

<template>
  <div ref="host" class="viewport"></div>
</template>

<style scoped>
.viewport {
  position: relative;
  width: 100%;
  height: 100%;
  overflow: hidden;
}
.viewport :deep(canvas) {
  display: block;
  width: 100% !important;
  height: 100% !important;
}
</style>






















