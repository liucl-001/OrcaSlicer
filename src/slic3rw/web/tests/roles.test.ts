// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

import { describe, expect, it } from 'vitest'
import { legendFor, roleStyle, ROLE_STYLES } from '../src/lib/roles'

describe('roleStyle', () => {
  it('uses the table colour for a known role', () => {
    expect(roleStyle('external_perimeter', 1).colour).toBe('#ff6b6b')
  })

  it('falls back deterministically for a role the table does not know', () => {
    const first = roleStyle('weird_role', 7)
    const second = roleStyle('weird_role', 7)
    expect(first.colour).toBe(second.colour)
    expect(first.label).toBe('weird_role')
  })

  it('gives different unknown roles different colours', () => {
    expect(roleStyle('a', 1).colour).not.toBe(roleStyle('a', 2).colour)
  })
})

describe('legendFor', () => {
  it('lists roles in table order, not in the order the service reported them', () => {
    const legend = legendFor([
      { id: 5, name: 'internal_infill' },
      { id: 1, name: 'external_perimeter' },
    ])
    expect(legend.map((item) => item.name)).toEqual(['external_perimeter', 'internal_infill'])
  })

  it('keeps unknown roles instead of dropping them', () => {
    const legend = legendFor([{ id: 42, name: 'mystery' }])
    expect(legend).toHaveLength(1)
    expect(legend[0].id).toBe(42)
  })

  it('returns an empty legend when nothing was sliced', () => {
    expect(legendFor([])).toEqual([])
  })

  it('carries ids through so the toggle can address the role', () => {
    const [first] = legendFor([{ id: 3, name: 'skirt' }])
    expect(first.id).toBe(3)
    expect(ROLE_STYLES.some((style) => style.name === first.name)).toBe(true)
  })
})
