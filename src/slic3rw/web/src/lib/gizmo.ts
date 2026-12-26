// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

/** The object gizmo of the wx canvas: one mode at a time, drawn as handles on the selected object.
 *  Everything that can be decided without a renderer lives here, so the drag arithmetic is testable
 *  in isolation from three.js. */

export type GizmoMode = 'move' | 'rotate' | 'scale' | null

/** The modes in toolbar order, matching ObjectManipulation's move / rotate / scale group. */
export const GIZMO_MODES = ['move', 'rotate', 'scale'] as const

export type GizmoStep = (typeof GIZMO_MODES)[number]

/** What a finished drag amounts to, in the units `object.transform` takes. The service applies each
 *  field onto the object's current transform, so these are differences, not absolute poses. */
export interface TransformDelta {
  translate?: [number, number, number]
  rotate?: number
  scale?: number
}

/** Where an object sits, as three.js reports it after a drag: the mesh starts at identity because the
 *  vertices carry the real pose, so whatever the gizmo leaves behind is the drag itself. */
export interface MeshPose {
  position: [number, number, number]
  /** Rotation around Z in radians — the only axis the slicer turns an object about. */
  rotationZ: number
  /** Uniform scale, read off the X handle. */
  scale: number
}

/** Clicking the mode that is already on turns the gizmo off, the way the wx gizmo behaves when the
 *  active button is pressed again. */
export function toggleGizmo(current: GizmoMode, step: GizmoStep): GizmoMode {
  return current === step ? null : step
}

/** TransformControls names translation differently from the rest. */
export function controlMode(mode: GizmoStep): 'translate' | 'rotate' | 'scale' {
  return mode === 'move' ? 'translate' : mode
}

/** Which handles to draw, and in which space the drag is measured.
 *
 *  Move keeps all three axes in world space, because the object is being placed on a bed whose axes
 *  are the world's. Rotate shows only Z and works in local space: the slicer turns objects about the
 *  plate normal, never about X or Y, and the handle then leans with the part it belongs to. Scale
 *  shows only the X handle and drags it in local space; the factor is applied uniformly, which is what
 *  the wx gizmo does — a single factor, not three. */
export function gizmoHandles(mode: GizmoStep): {
  showX: boolean
  showY: boolean
  showZ: boolean
  space: 'world' | 'local'
} {
  if (mode === 'rotate') return { showX: false, showY: false, showZ: true, space: 'local' }
  if (mode === 'scale') return { showX: true, showY: false, showZ: false, space: 'local' }
  return { showX: true, showY: true, showZ: true, space: 'world' }
}

/** A drag that moved the object by less than this is a click on the handle, not a move. */
const MOVE_EPSILON = 0.001
const ROTATE_EPSILON = 0.01
const SCALE_EPSILON = 0.0005

const round = (value: number, digits: number) => {
  const factor = 10 ** digits
  return Math.round(value * factor) / factor
}

/** Turn what the drag left on the mesh into the delta the service takes, or null when it was too
 *  small to be worth a round trip (a click on a handle, a jitter of the pointer). */
export function dragDelta(mode: GizmoStep, from: MeshPose, to: MeshPose): TransformDelta | null {
  if (mode === 'move') {
    const translate: [number, number, number] = [
      round(to.position[0] - from.position[0], 3),
      round(to.position[1] - from.position[1], 3),
      round(to.position[2] - from.position[2], 3),
    ]
    const moved = translate.some((value) => Math.abs(value) > MOVE_EPSILON)
    return moved ? { translate } : null
  }

  if (mode === 'rotate') {
    // Normalise into (-180, 180]: three can hand back 359.9° for a one-degree turn the other way.
    let degrees = ((to.rotationZ - from.rotationZ) * 180) / Math.PI
    degrees = (((degrees % 360) + 540) % 360) - 180
    return Math.abs(degrees) > ROTATE_EPSILON ? { rotate: round(degrees, 2) } : null
  }

  if (from.scale === 0) return null
  const factor = to.scale / from.scale
  if (!Number.isFinite(factor) || factor <= 0) return null
  return Math.abs(factor - 1) > SCALE_EPSILON ? { scale: round(factor, 4) } : null
}
