// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.

import { describe, expect, it } from 'vitest'
import { viewCamera, viewDirection, viewForKey, viewUp } from '../src/lib/view'

const bed = { min: [0, 0, 0] as [number, number, number], max: [450, 450, 400] as [number, number, number] }

describe('viewDirection', () => {
  it('puts the camera on the side each view is named after', () => {
    expect(viewDirection('front')).toEqual([0, -1, 0])
    expect(viewDirection('back')).toEqual([0, 1, 0])
    expect(viewDirection('left')).toEqual([-1, 0, 0])
    expect(viewDirection('right')).toEqual([1, 0, 0])
    expect(viewDirection('top')).toEqual([0, 0, 1])
    expect(viewDirection('bottom')).toEqual([0, 0, -1])
  })

  it('keeps the three-quarter view a unit vector in the front-right-top octant', () => {
    const [x, y, z] = viewDirection('iso')
    expect(x).toBeGreaterThan(0)
    expect(y).toBeLessThan(0)
    expect(z).toBeGreaterThan(0)
    expect(Math.hypot(x, y, z)).toBeCloseTo(1, 10)
  })
})

describe('viewUp', () => {
  it('gives the top and bottom views their own up, since the world up is the axis they look along', () => {
    expect(viewUp('top')).toEqual([0, 1, 0])
    expect(viewUp('bottom')).toEqual([0, -1, 0])
  })

  it('uses the world up for every other view', () => {
    expect(viewUp('front')).toEqual([0, 0, 1])
    expect(viewUp('iso')).toEqual([0, 0, 1])
  })
})

describe('viewCamera', () => {
  it('aims at the centre of the box whatever the direction', () => {
    for (const name of ['iso', 'front', 'top', 'bottom'] as const) {
      expect(viewCamera(name, bed).target).toEqual([225, 225, 200])
    }
  })

  it('sits the camera along the direction from that centre', () => {
    const pose = viewCamera('top', bed)
    expect(pose.position[0]).toBeCloseTo(225, 6)
    expect(pose.position[1]).toBeCloseTo(225, 6)
    expect(pose.position[2]).toBeGreaterThan(200)
  })

  it('measures the same distance a horizontal and a vertical view, so switching does not zoom', () => {
    const distance = (name: 'front' | 'top') => {
      const pose = viewCamera(name, bed)
      return Math.hypot(
        pose.position[0] - pose.target[0],
        pose.position[1] - pose.target[1],
        pose.position[2] - pose.target[2],
      )
    }
    expect(distance('front')).toBeCloseTo(distance('top'), 6)
  })

  it('backs off far enough that the box fits: the distance exceeds half the box diagonal', () => {
    const pose = viewCamera('iso', bed)
    const distance = Math.hypot(
      pose.position[0] - pose.target[0],
      pose.position[1] - pose.target[1],
      pose.position[2] - pose.target[2],
    )
    expect(distance).toBeGreaterThan(0.5 * Math.hypot(450, 450, 400))
  })

  it('a taller aspect only firms up the fit, never breaks it', () => {
    const wide = viewCamera('front', bed, 45, 4)
    const narrow = viewCamera('front', bed, 45, 0.3)
    const reach = (pose: typeof wide) =>
      Math.hypot(
        pose.position[0] - pose.target[0],
        pose.position[1] - pose.target[1],
        pose.position[2] - pose.target[2],
      )
    expect(reach(narrow)).toBeGreaterThanOrEqual(reach(wide))
  })
})

describe('viewForKey', () => {
  it('maps the number keys the way the wx canvas does', () => {
    expect(['1', '2', '3', '4', '5', '6', '0'].map(viewForKey)).toEqual([
      'front',
      'back',
      'left',
      'right',
      'top',
      'bottom',
      'iso',
    ])
  })

  it('ignores anything else', () => {
    expect(viewForKey('g')).toBeNull()
    expect(viewForKey('Enter')).toBeNull()
  })
})
