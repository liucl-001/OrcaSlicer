// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

import { describe, expect, it } from 'vitest'
import { controlMode, dragDelta, gizmoHandles, toggleGizmo } from '../src/lib/gizmo'
import type { MeshPose } from '../src/lib/gizmo'

const pose = (position: [number, number, number], rotationZ = 0, scale = 1): MeshPose => ({
  position,
  rotationZ,
  scale,
})

describe('the object gizmo mode', () => {
  it('turns off when the active mode is pressed again', () => {
    expect(toggleGizmo('move', 'move')).toBeNull()
    expect(toggleGizmo('rotate', 'rotate')).toBeNull()
    expect(toggleGizmo(null, 'scale')).toBe('scale')
  })

  it('switches straight from one mode to another', () => {
    expect(toggleGizmo('move', 'rotate')).toBe('rotate')
  })

  it('translates the name TransformControls uses', () => {
    expect(controlMode('move')).toBe('translate')
    expect(controlMode('rotate')).toBe('rotate')
    expect(controlMode('scale')).toBe('scale')
  })
})

describe('the handles each mode shows', () => {
  it('moves in world space with all three axes', () => {
    expect(gizmoHandles('move')).toEqual({ showX: true, showY: true, showZ: true, space: 'world' })
  })

  it('rotates about the plate normal only, in local space', () => {
    expect(gizmoHandles('rotate')).toEqual({ showX: false, showY: false, showZ: true, space: 'local' })
  })

  it('scales along one handle, uniformly', () => {
    expect(gizmoHandles('scale')).toEqual({ showX: true, showY: false, showZ: false, space: 'local' })
  })
})

describe('what a drag amounts to', () => {
  it('reads a move as millimetres of translation', () => {
    expect(dragDelta('move', pose([0, 0, 0]), pose([12.5, -3, 0]))).toEqual({
      translate: [12.5, -3, 0],
    })
  })

  it('ignores a move too small to see, so a click on a handle sends nothing', () => {
    expect(dragDelta('move', pose([10, 10, 0]), pose([10.0005, 10, 0]))).toBeNull()
  })

  it('reads a rotate as degrees around Z', () => {
    const out = dragDelta('rotate', pose([0, 0, 0], 0), pose([0, 0, 0], Math.PI / 2))
    expect(out?.rotate).toBeCloseTo(90, 6)
  })

  it('normalises a turn the short way round', () => {
    // 359.9° clockwise is a tenth of a degree the other way, not a full turn.
    const out = dragDelta('rotate', pose([0, 0, 0], 0), pose([0, 0, 0], (359.9 * Math.PI) / 180))
    expect(out?.rotate).toBeCloseTo(-0.1, 6)
  })

  it('ignores a rotate that did not happen', () => {
    expect(dragDelta('rotate', pose([0, 0, 0], 0.5), pose([0, 0, 0], 0.500005))).toBeNull()
  })

  it('reads a scale as the factor between the two states', () => {
    expect(dragDelta('scale', pose([0, 0, 0], 0, 1), pose([0, 0, 0], 0, 1.25))).toEqual({
      scale: 1.25,
    })
  })

  it('ignores a scale that did not happen', () => {
    expect(dragDelta('scale', pose([0, 0, 0], 0, 2), pose([0, 0, 0], 0, 2))).toBeNull()
  })

  it('refuses to scale from nothing', () => {
    expect(dragDelta('scale', pose([0, 0, 0], 0, 0), pose([0, 0, 0], 0, 1))).toBeNull()
  })
})
