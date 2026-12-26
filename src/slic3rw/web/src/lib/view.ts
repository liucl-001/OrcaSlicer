// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.
//
// The fixed camera views: the six axis directions plus the three-quarter one the app opens on, and
// the up vector each of them needs. Kept out of the component because the numbers are the whole
// behaviour and they can be asserted without a renderer.

import { frameDistance } from './scene'
import type { BBox } from './slicer'

/** `front` looks at the model's front, i.e. the camera sits on the −Y side of the plate. */
export type ViewName = 'iso' | 'front' | 'back' | 'left' | 'right' | 'top' | 'bottom'

export const VIEW_NAMES: ViewName[] = ['iso', 'front', 'back', 'left', 'right', 'top', 'bottom']

/** Unit vector from the framed box's centre towards the camera. */
export function viewDirection(name: ViewName): [number, number, number] {
  switch (name) {
    case 'front':
      return [0, -1, 0]
    case 'back':
      return [0, 1, 0]
    case 'left':
      return [-1, 0, 0]
    case 'right':
      return [1, 0, 0]
    case 'top':
      return [0, 0, 1]
    case 'bottom':
      return [0, 0, -1]
    case 'iso':
    default: {
      // The three-quarter view from the front-right, the angle every slicer opens on.
      const length = Math.hypot(0.62, 0.86, 0.62)
      return [0.62 / length, -0.86 / length, 0.62 / length]
    }
  }
}

/** The world's up is +Z, which is exactly the axis the top and bottom views look along — so those two
 *  need their own up vector or the camera matrix is degenerate and the plate renders as a line. */
export function viewUp(name: ViewName): [number, number, number] {
  if (name === 'top') return [0, 1, 0]
  if (name === 'bottom') return [0, -1, 0]
  return [0, 0, 1]
}

export interface CameraPose {
  position: [number, number, number]
  target: [number, number, number]
  up: [number, number, number]
}

/** Where the camera goes for a named view of `box`, at the same distance the orbiting frame uses. */
export function viewCamera(name: ViewName, box: BBox, fovDeg = 45, aspect = 1): CameraPose {
  const target: [number, number, number] = [
    (box.min[0] + box.max[0]) / 2,
    (box.min[1] + box.max[1]) / 2,
    (box.min[2] + box.max[2]) / 2,
  ]
  const distance = frameDistance(box, fovDeg, aspect)
  const direction = viewDirection(name)
  return {
    position: [
      target[0] + direction[0] * distance,
      target[1] + direction[1] * distance,
      target[2] + direction[2] * distance,
    ],
    target,
    up: viewUp(name),
  }
}

/** Keyboard shortcuts, as handled by the wx canvas: 1–6 are the six side views, 0 the three-quarter
 *  one. Returns null for anything else. */
export function viewForKey(key: string): ViewName | null {
  switch (key) {
    case '1':
      return 'front'
    case '2':
      return 'back'
    case '3':
      return 'left'
    case '4':
      return 'right'
    case '5':
      return 'top'
    case '6':
      return 'bottom'
    case '0':
      return 'iso'
    default:
      return null
  }
}

