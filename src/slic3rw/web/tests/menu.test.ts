// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.

import { describe, expect, it } from 'vitest'
import { blankMenu, menuPlacement, objectMenu } from '../src/lib/menu'

describe('menuPlacement', () => {
  const viewport = { width: 1000, height: 800 }

  it('opens down and to the right of the cursor when there is room', () => {
    expect(menuPlacement(100, 120, 160, 200, viewport)).toEqual({ left: 100, top: 120 })
  })

  it('flips left when the menu would run off the right edge', () => {
    // 900 + 160 + 4 > 1000, so it opens to the left of the cursor instead of being clamped.
    expect(menuPlacement(900, 120, 160, 200, viewport)).toEqual({ left: 740, top: 120 })
  })

  it('flips up when the menu would run off the bottom edge', () => {
    expect(menuPlacement(100, 700, 160, 200, viewport)).toEqual({ left: 100, top: 500 })
  })

  it('never leaves the viewport on a window smaller than the menu', () => {
    const tiny = { width: 120, height: 120 }
    const placed = menuPlacement(100, 100, 160, 200, tiny)
    expect(placed.left).toBeGreaterThanOrEqual(4)
    expect(placed.top).toBeGreaterThanOrEqual(4)
  })
})

describe('objectMenu', () => {
  it('offers the object actions the service has', () => {
    const ids = objectMenu(false).map((item) => item.id)
    expect(ids).toEqual(['duplicate', 'center', 'drop', 'remove', 'split', 'layerheight'])
  })

  it('disables everything while the workbench is busy', () => {
    expect(objectMenu(true).every((item) => item.disabled)).toBe(true)
  })

  it('keeps the two actions without an RPC visible and says which method they wait for', () => {
    const waiting = objectMenu(false).filter((item) => item.needs)
    expect(waiting.map((item) => [item.id, item.needs])).toEqual([
      ['split', 'object.split'],
      ['layerheight', 'layer.edit'],
    ])
    expect(waiting.every((item) => item.disabled)).toBe(true)
  })

  it('marks delete as the destructive one, and separates it from the rest', () => {
    const remove = objectMenu(false).find((item) => item.id === 'remove')
    expect(remove?.danger).toBe(true)
    expect(remove?.separator).toBe(true)
  })
})

describe('blankMenu', () => {
  it('only offers ways to put something on the plate', () => {
    expect(blankMenu(false).map((item) => item.id)).toEqual(['add', 'arrange', 'addplate'])
  })

  it('is not destructively marked anywhere, since nothing exists to destroy', () => {
    expect(blankMenu(false).some((item) => item.danger)).toBe(false)
  })

  it('disables everything while the workbench is busy', () => {
    expect(blankMenu(true).every((item) => item.disabled)).toBe(true)
  })
})
