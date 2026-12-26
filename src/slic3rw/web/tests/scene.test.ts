// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// The scene builders are pure geometry, so they are checked against the numbers the service sends
// rather than against a screenshot. A regression here is a wrong picture with no other symptom.

import { describe, expect, it } from 'vitest'
import * as THREE from 'three'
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
  unionBox,
} from '../src/lib/scene'
import type { BBox, BedInfo, LayerPreview, MeshInfo, SeamPreview, ToolpathPreview } from '../src/lib/slicer'

const bed: BedInfo = {
  plate: 1,
  shape: [
    [0, 0],
    [220, 0],
    [220, 220],
    [0, 220],
  ],
  printable_height: 250,
  origin: [0, 0, 0],
}

// A unit tetrahedron: 4 vertices, 4 facets.
const tetra: MeshInfo = {
  id: 0,
  name: 'tetra',
  vertices: [0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1],
  indices: [0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3],
  parts: [{ index: 0, name: 'Body', type: 1, facets: 4 }],
  bbox: { min: [0, 0, 0], max: [1, 1, 1] },
}

function positions(geometry: THREE.BufferGeometry): Float32Array {
  return geometry.getAttribute('position').array as Float32Array
}

describe('bedOutline', () => {
  it('closes the loop back to the first corner', () => {
    const geometry = bedOutline(bed)
    const points = geometry.getAttribute('position')
    expect(points.count).toBe(5)
    expect([points.getX(4), points.getY(4)]).toEqual([0, 0])
  })

  it('survives a bed with no shape', () => {
    expect(bedOutline({ ...bed, shape: [] }).getAttribute('position').count).toBe(0)
  })
})

describe('bedPlate', () => {
  it('stays in the XY plane, where the scene up axis is', () => {
    const normal = bedPlate(bed).getAttribute('normal')
    for (let i = 0; i < normal.count; i++) expect(normal.getZ(i)).toBeCloseTo(1)
  })
})

describe('gridLines', () => {
  it('stays inside the bed footprint instead of spreading under the plate', () => {
    const values = gridLines(400, 200, 10)
    // 41 columns of lines and 21 rows, two endpoints each, three floats per endpoint.
    expect(values.length).toBe((41 * 2 + 21 * 2) * 3)
    const xs = Array.from({ length: values.length / 3 }, (_, i) => values[i * 3])
    const ys = Array.from({ length: values.length / 3 }, (_, i) => values[i * 3 + 1])
    expect(Math.min(...xs)).toBe(0)
    expect(Math.max(...xs)).toBe(400)
    expect(Math.max(...ys)).toBe(200)
    for (let i = 0; i < values.length / 3; i++) expect(values[i * 3 + 2]).toBe(0)
  })

  it('keeps a whole number of cells when the step does not divide the bed', () => {
    const values = gridLines(205, 205, 10)
    // 205/10 rounds to 21 cells, so 22 lines each way, and the last line lands on the edge.
    expect(values.length / 3 / 2).toBe(22 + 22)
    expect(values[(values.length / 3 - 1) * 3 + 1]).toBe(205)
  })
})

describe('meshGeometry', () => {
  it('carries the service vertices and facets through unchanged', () => {
    const geometry = meshGeometry(tetra)
    expect(geometry.getAttribute('position').count).toBe(4)
    expect(geometry.getIndex()?.count).toBe(12)
    expect(geometry.boundingBox?.max.toArray()).toEqual([1, 1, 1])
  })
})

describe('toolpathPaths', () => {
  const preview: ToolpathPreview = {
    layer_count: 2,
    roles: [
      { id: 1, name: 'external_perimeter' },
      { id: 4, name: 'internal_infill' },
    ],
    layers: [
      { index: 0, layer_id: 0, z: 0.2, roles: { '1': [0, 0, 10, 0], '4': [0, 5, 10, 5] } },
      { index: 1, layer_id: 1, z: 0.4, roles: { '1': [0, 1, 10, 1] } },
    ],
  }

  it('builds one geometry per role', () => {
    const parts = toolpathPaths(preview)
    expect(parts.map((part) => part.id).sort()).toEqual([1, 4])
  })

  it('puts each segment at its own layer height', () => {
    const wall = toolpathPaths(preview).find((part) => part.id === 1)!
    const positions = wall.geometry.getAttribute('position')
    // two layers × one segment × two vertices
    expect(positions.count).toBe(4)
    expect(positions.getZ(0)).toBeCloseTo(0.2)
    expect(positions.getZ(2)).toBeCloseTo(0.4)
  })

  it('stops at the layer limit so the slider builds the print up', () => {
    const wall = toolpathPaths(preview, 1).find((part) => part.id === 1)!
    expect(wall.geometry.getAttribute('position').count).toBe(2)
  })

  it('leaves out a role the legend switched off', () => {
    const parts = toolpathPaths(preview, Number.POSITIVE_INFINITY, { 4: false })
    expect(parts.map((part) => part.id)).toEqual([1])
  })

  it('returns nothing when every role is hidden', () => {
    expect(toolpathPaths(preview, Number.POSITIVE_INFINITY, { 1: false, 4: false })).toEqual([])
  })
})

describe('layerPaths', () => {
  const preview: LayerPreview = {
    layer_count: 2,
    from: 0,
    to: 1,
    layers: [
      { index: 0, layer_id: 0, z: 0.2, extrusion: [0, 0, 10, 0], support: [], travel: [10, 0, 10, 10] },
      { index: 1, layer_id: 1, z: 0.4, extrusion: [0, 0, 10, 0, 10, 0, 10, 10] },
    ],
  }

  it('turns each flat segment into two vertices at that layer height', () => {
    const { extrusion } = layerPaths(preview)
    const array = positions(extrusion)
    expect(extrusion.getAttribute('position').count).toBe(6)
    // The buffer is Float32, so heights come back with float32 rounding; compare approximately.
    const first = Array.from(array.slice(0, 6)).map((v) => Number(v.toFixed(3)))
    expect(first).toEqual([0, 0, 0.2, 10, 0, 0.2])
    const second = Array.from(array.slice(12, 18)).map((v) => Number(v.toFixed(3)))
    expect(second).toEqual([10, 0, 0.4, 10, 10, 0.4])
  })

  it('keeps support and travel in their own buffers', () => {
    const { support, travel } = layerPaths(preview)
    expect(support.getAttribute('position').count).toBe(0)
    expect(travel.getAttribute('position').count).toBe(2)
    expect(positions(travel)[5]).toBeCloseTo(0.2)
  })

  it('ignores a trailing partial segment instead of producing NaN vertices', () => {
    const { extrusion } = layerPaths({
      ...preview,
      layers: [{ index: 0, layer_id: 0, z: 0.2, extrusion: [0, 0, 10] }],
    })
    expect(extrusion.getAttribute('position').count).toBe(0)
  })
})

describe('seamPoints', () => {
  it('lifts the markers just off their layer', () => {
    const seam: SeamPreview = {
      count: 2,
      points: [
        { x: 1, y: 2, z: 0.2, layer_id: 1, source: 'processor' },
        { x: 3, y: 4, z: 0.4, layer_id: 2, source: 'wall_start' },
      ],
    }
    const array = positions(seamPoints(seam))
    expect(Array.from(array.slice(0, 3))).toEqual([1, 2, 0.25])
    expect(array[5]).toBeCloseTo(0.45)
  })
})

describe('overhangGeometry', () => {
  it('cuts only the requested facets out of the merged mesh', () => {
    const geometry = overhangGeometry(tetra, [1])
    const array = positions(geometry)
    expect(array.length).toBe(9)
    // Facet 1 is (0,1,3).
    expect(Array.from(array)).toEqual([0, 0, 0, 1, 0, 0, 0, 0, 1])
    expect(geometry.getAttribute('normal').count).toBe(3)
  })

  it('produces an empty geometry when nothing overhangs', () => {
    expect(positions(overhangGeometry(tetra, [])).length).toBe(0)
  })
})

describe('supportGeometry', () => {
  it('uses the world-space vertices the service sent, without re-centring them', () => {
    const geometry = supportGeometry({
      object: 0,
      role: 'enforcer',
      vertices: [100, 100, 0, 110, 100, 0, 100, 110, 5],
      triangles: [0, 1, 2],
    })
    const array = positions(geometry)
    expect(Array.from(array.slice(0, 3))).toEqual([100, 100, 0])
    expect(geometry.getIndex()?.count).toBe(3)
    expect(geometry.getAttribute('normal').count).toBe(3)
  })
})

describe('unionBox', () => {
  it('returns null for no boxes', () => {
    expect(unionBox([])).toBeNull()
  })

  it('spans every box it is given', () => {
    const box = unionBox([
      { min: [0, 0, 0], max: [1, 2, 3] },
      { min: [-1, 1, 0], max: [0, 4, 1] },
    ])
    expect(box).toEqual({ min: [-1, 0, 0], max: [1, 4, 3] })
  })
})

describe('frameBox', () => {
  it('looks down on the scene with +Z up', () => {
    const framed = frameBox({ min: [0, 0, 0], max: [220, 220, 0] }, 45, 1.6)
    expect(framed.target.toArray()).toEqual([110, 110, 0])
    expect(framed.position.z).toBeGreaterThan(0)
    expect(framed.near).toBeGreaterThan(0)
    expect(framed.far).toBeGreaterThan(framed.position.length() - framed.target.length())
  })

  it('pulls back far enough that the box fits the narrower field of view', () => {
    const box = { min: [0, 0, 0], max: [200, 200, 200] } as BBox
    const wide = frameBox(box, 45, 2)
    const tall = frameBox(box, 45, 0.5)
    expect(tall.position.distanceTo(tall.target)).toBeGreaterThan(wide.position.distanceTo(wide.target))
  })

  it('keeps a degenerate box at a usable distance', () => {
    const framed = frameBox({ min: [0, 0, 0], max: [0, 0, 0] })
    expect(framed.position.distanceTo(framed.target)).toBeGreaterThan(10)
  })
})
