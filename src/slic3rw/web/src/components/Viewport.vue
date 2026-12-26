<!-- Copyright (c) 2026 liucl
     slic3rw is licensed under Mulan PSL v2.
     You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
     See the LICENSE file in src/slic3rw for the full text. -->
<script setup lang="ts">
// The 3D view. It draws the bed, the objects and the layer paths the service returned, in the
// service's own coordinates: no scaling, no re-centring, no second opinion about where a part is.
import { onBeforeUnmount, onMounted, ref, watch } from 'vue'
import * as THREE from 'three'
import { OrbitControls } from 'three/addons/controls/OrbitControls.js'
import { TransformControls } from 'three/addons/controls/TransformControls.js'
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
let controls: OrbitControls | null = null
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
      return {
        vertices: attribute ? attribute.count : -1,
        min: box ? [round(box.min.x), round(box.min.y), round(box.min.z)] : null,
        max: box ? [round(box.max.x), round(box.max.y), round(box.max.z)] : null,
      }
    }),

    layers: layerGroup.children.length,
    gizmo: gizmo
      ? {
          mode: props.gizmo,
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
  gridGroup.add(new THREE.LineSegments(geometry, new THREE.LineBasicMaterial({ color: 0x6e7f96 })))
  // Between the plate (-0.2) and the outline (0): visible on the plate, hidden by nothing.
  gridGroup.position.z = -0.1
}

function buildBed(bed: BedInfo | null) {
  disposeGroup(bedGroup)
  if (!bed) return
  const surface = new THREE.Mesh(
    bedPlate(bed),
    new THREE.MeshStandardMaterial({ color: 0x39465c, metalness: 0.05, roughness: 0.95, side: THREE.DoubleSide }),
  )
  surface.position.z = -0.2
  bedGroup.add(surface)
  bedGroup.add(new THREE.Line(bedOutline(bed), new THREE.LineBasicMaterial({ color: 0x8aa6cc })))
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

function onPointerDown(event: PointerEvent) {
  if (event.button !== 0) return
  pressed = { x: event.clientX, y: event.clientY }

  if (props.gizmo !== 'move' || props.selected === null) return
  if (pick(event.clientX, event.clientY) !== props.selected) return
  const mesh = selectedMesh()
  if (!mesh) return
  const bottom = new THREE.Box3().setFromObject(mesh).min.z
  const plane = new THREE.Plane(new THREE.Vector3(0, 0, 1), -bottom)
  const grab = pointOnPlane(event.clientX, event.clientY, plane)
  if (!grab) return
  sliding = { mesh, plane, grab, moved: new THREE.Vector3() }
  // The camera must not orbit while a part is being slid.
  if (controls) controls.enabled = false
}

function onPointerMove(event: PointerEvent) {
  if (!sliding) return
  const point = pointOnPlane(event.clientX, event.clientY, sliding.plane)
  if (!point) return
  sliding.moved.set(point.x - sliding.grab.x, point.y - sliding.grab.y, 0)
  sliding.mesh.position.copy(sliding.moved)
  // The selection box is a separate group, so it has to be carried along by hand.
  selectionGroup.position.copy(sliding.moved)
}

function onPointerUp(event: PointerEvent) {
  if (sliding) {
    const moved = sliding.moved.clone()
    sliding = null
    if (controls) controls.enabled = true
    selectionGroup.position.set(0, 0, 0)
    pressed = null
    const delta = dragDelta(
      'move',
      { position: [0, 0, 0], rotationZ: 0, scale: 1 },
      { position: [moved.x, moved.y, 0], rotationZ: 0, scale: 1 },
    )
    if (delta) emit('transform', delta)
    // A slide ends with a pointerup, and the click that follows it must not re-pick.
    handleDragged = true
    setTimeout(() => { handleDragged = false }, 0)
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

function onContextMenu(event: MouseEvent) {
  event.preventDefault()
  emit('menu', { id: pick(event.clientX, event.clientY), x: event.clientX, y: event.clientY })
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
    // Orbiting while a handle is being dragged would move the handle out from under the pointer.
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

  controls = new OrbitControls(camera, renderer.domElement)
  controls.enableDamping = true
  controls.dampingFactor = 0.08
  ensureGizmo()

  // Pick and menu live on the host element: the canvas can be recreated by the renderer, the div
  // cannot, so the listeners never outlive what they are attached to.
  host.value.addEventListener('pointerdown', onPointerDown)
  host.value.addEventListener('pointermove', onPointerMove)
  host.value.addEventListener('pointerup', onPointerUp)
  host.value.addEventListener('contextmenu', onContextMenu)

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
  host.value?.removeEventListener('pointerdown', onPointerDown)
  host.value?.removeEventListener('pointermove', onPointerMove)
  host.value?.removeEventListener('pointerup', onPointerUp)
  host.value?.removeEventListener('contextmenu', onContextMenu)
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

watch(() => props.bed, (bed) => { buildBed(bed); buildGrid(bed); fit() }, { immediate: true })
watch(() => props.meshes, (meshes) => { buildObjects(meshes); fit(); syncGizmo() }, { deep: false })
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






















