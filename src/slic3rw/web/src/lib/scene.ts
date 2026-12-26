// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// Geometry the scene draws, built from what the service returned and nothing else. Keeping the
// builders here (rather than inside the component) means they can be unit-tested without a canvas.

import * as THREE from 'three'
import type { BBox, BedInfo, LayerPreview, MeshInfo, SeamPreview, SupportVolume, ToolpathPreview } from './slicer'

export function bedOutline(bed: BedInfo): THREE.BufferGeometry {
  const points = bed.shape.map(([x, y]) => new THREE.Vector3(x, y, 0))
  if (points.length > 0) points.push(points[0].clone())
  return new THREE.BufferGeometry().setFromPoints(points)
}

export function bedPlate(bed: BedInfo): THREE.BufferGeometry {
  // ShapeGeometry is already in the XY plane facing +Z, which is this scene's up axis: the plate
  // needs no rotation, and rotating it (as an XZ-floor scene would) stands it up vertically and
  // hides everything on the plate behind it.
  const shape = new THREE.Shape(bed.shape.map(([x, y]) => new THREE.Vector2(x, y)))
  return new THREE.ShapeGeometry(shape)
}

export function meshGeometry(mesh: MeshInfo): THREE.BufferGeometry {
  const geometry = new THREE.BufferGeometry()
  geometry.setAttribute('position', new THREE.Float32BufferAttribute(mesh.vertices, 3))
  geometry.setIndex(mesh.indices)
  geometry.computeVertexNormals()
  geometry.computeBoundingBox()
  return geometry
}

/** Layer paths as line segments. Extrusion, support and travel are three separate geometries so the
 *  scene can style and toggle them independently; each layer contributes its z to the pair of
 *  vertices the segment needs, so one buffer can hold the whole range. */
export function layerPaths(preview: LayerPreview): {
  extrusion: THREE.BufferGeometry
  support: THREE.BufferGeometry
  travel: THREE.BufferGeometry
} {
  const extrusion: number[] = []
  const support: number[] = []
  const travel: number[] = []

  for (const layer of preview.layers) {
    appendSegments(extrusion, layer.extrusion, layer.z)
    appendSegments(support, layer.support, layer.z)
    appendSegments(travel, layer.travel, layer.z)
  }

  const build = (values: number[]) => {
    const geometry = new THREE.BufferGeometry()
    geometry.setAttribute('position', new THREE.Float32BufferAttribute(values, 3))
    return geometry
  }
  return { extrusion: build(extrusion), support: build(support), travel: build(travel) }
}

function appendSegments(target: number[], flat: number[] | undefined, z: number) {
  if (!flat) return
  for (let i = 0; i + 3 < flat.length; i += 4) {
    target.push(flat[i], flat[i + 1], z, flat[i + 2], flat[i + 3], z)
  }
}

/** Toolpaths split per extrusion role, one geometry each so the legend can switch roles on and off
 *  without rebuilding the rest. Only the layers up to `limit` are contributed, which is how the
 *  layer slider shows a print being built instead of the whole finished object at once. */
export function toolpathPaths(
  preview: ToolpathPreview,
  limit = Number.POSITIVE_INFINITY,
  visible: Record<number, boolean> = {},
): { id: number; geometry: THREE.BufferGeometry }[] {
  const buffers = new Map<number, number[]>()
  let index = 0
  for (const layer of preview.layers) {
    index++
    if (index > limit) break
    for (const [key, flat] of Object.entries(layer.roles)) {
      const id = Number(key)
      if (visible[id] === false) continue
      const target = buffers.get(id) ?? []
      appendSegments(target, flat, layer.z)
      buffers.set(id, target)
    }
  }
  const out: { id: number; geometry: THREE.BufferGeometry }[] = []
  for (const [id, values] of buffers) {
    const geometry = new THREE.BufferGeometry()
    geometry.setAttribute('position', new THREE.Float32BufferAttribute(values, 3))
    out.push({ id, geometry })
  }
  return out
}

/** Seam points as a geometry. They sit a hair above the layer the service reported, so they read as
 *  dots on the wall instead of fighting the surface they belong to. */
export function seamPoints(preview: SeamPreview): THREE.BufferGeometry {
  const positions = new Float32Array(preview.points.length * 3)
  preview.points.forEach((point, i) => {
    positions[i * 3] = point.x
    positions[i * 3 + 1] = point.y
    positions[i * 3 + 2] = point.z + 0.05
  })
  const geometry = new THREE.BufferGeometry()
  geometry.setAttribute('position', new THREE.BufferAttribute(positions, 3))
  return geometry
}

/** The given facets of `mesh`, as their own geometry — a highlight on the faces the service called
 *  overhanging, cut from the same vertices the mesh was built from. */
export function overhangGeometry(mesh: MeshInfo, facets: number[]): THREE.BufferGeometry {
  const positions = new Float32Array(facets.length * 9)
  let out = 0
  for (const facet of facets) {
    for (let corner = 0; corner < 3; corner++) {
      const vertex = mesh.indices[facet * 3 + corner]
      positions[out++] = mesh.vertices[vertex * 3]
      positions[out++] = mesh.vertices[vertex * 3 + 1]
      positions[out++] = mesh.vertices[vertex * 3 + 2]
    }
  }
  const geometry = new THREE.BufferGeometry()
  geometry.setAttribute('position', new THREE.BufferAttribute(positions, 3))
  geometry.computeVertexNormals()
  return geometry
}

/** A support enforcer or blocker as its own geometry. Enforcers read as "supports go here", blockers
 *  as "never here", so they are drawn in different colours by the caller. */
export function supportGeometry(volume: SupportVolume): THREE.BufferGeometry {
  const geometry = new THREE.BufferGeometry()
  geometry.setAttribute('position', new THREE.Float32BufferAttribute(volume.vertices, 3))
  geometry.setIndex(volume.triangles)
  geometry.computeVertexNormals()
  return geometry
}

/** Floor grid, one line every `step` mm **inside the bed footprint**. The wx app paints this grid on
 *  the bed itself, so drawing it over a larger area put a second, bigger plane under the plate and
 *  the plate looked like it was floating above a carpet. The lines are built by hand instead of with
 *  GridHelper, which is square and cannot hug a rectangular bed. */
export function gridLines(width: number, depth: number, step = 10): Float32Array {
  const values: number[] = []
  const columns = Math.max(1, Math.round(width / step))
  const rows = Math.max(1, Math.round(depth / step))
  const dx = width / columns
  const dy = depth / rows
  for (let i = 0; i <= columns; i++) {
    const x = i * dx
    values.push(x, 0, 0, x, depth, 0)
  }
  for (let j = 0; j <= rows; j++) {
    const y = j * dy
    values.push(0, y, 0, width, y, 0)
  }
  return new Float32Array(values)
}

export function unionBox(boxes: BBox[]): BBox | null {
  if (boxes.length === 0) return null
  const min: [number, number, number] = [Infinity, Infinity, Infinity]
  const max: [number, number, number] = [-Infinity, -Infinity, -Infinity]
  for (const box of boxes) {
    for (let i = 0; i < 3; i++) {
      min[i] = Math.min(min[i], box.min[i])
      max[i] = Math.max(max[i], box.max[i])
    }
  }
  return { min, max }
}

/** How far the camera has to sit from `box` to hold all of it. Taken from the bounding sphere and the
 *  camera's own frustum, so a tall part and a wide plate both end up fully visible instead of one of
 *  them being cropped. Shared with the fixed views in `view.ts`, which need the same number. */
export function frameDistance(box: BBox, fovDeg = 45, aspect = 1): number {
  const radius =
    Math.max(
      0.5 * Math.hypot(box.max[0] - box.min[0], box.max[1] - box.min[1], box.max[2] - box.min[2]),
      10,
    )
  const vertical = (fovDeg * Math.PI) / 180
  const horizontal = 2 * Math.atan(Math.tan(vertical / 2) * Math.max(aspect, 0.1))
  return (radius / Math.sin(Math.min(vertical, horizontal) / 2)) * 1.15
}

/** Camera placement that frames `box`. +Z is up. */
export function frameBox(
  box: BBox,
  fovDeg = 45,
  aspect = 1,
): { position: THREE.Vector3; target: THREE.Vector3; near: number; far: number } {
  const target = new THREE.Vector3(
    (box.min[0] + box.max[0]) / 2,
    (box.min[1] + box.max[1]) / 2,
    (box.min[2] + box.max[2]) / 2,
  )
  const radius =
    Math.max(
      0.5 * Math.hypot(box.max[0] - box.min[0], box.max[1] - box.min[1], box.max[2] - box.min[2]),
      10,
    )
  const distance = frameDistance(box, fovDeg, aspect)
  // A three-quarter view from the front-right, the angle every slicer opens on.
  const direction = new THREE.Vector3(0.62, -0.86, 0.62).normalize()
  return {
    target,
    position: target.clone().addScaledVector(direction, distance),
    near: Math.max(radius / 100, 0.2),
    far: distance + radius * 4,
  }
}
