// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

import { describe, expect, it } from 'vitest'
import {
  fieldKind,
  filterOptions,
  formatValue,
  groupOptions,
  isVector,
  parseValue,
} from '../src/lib/settings'
import type { PresetOption } from '../src/lib/slicer'

function option(patch: Partial<PresetOption>): PresetOption {
  return {
    key: 'layer_height',
    label: 'Layer height',
    tooltip: 'Height of each layer',
    category: 'Quality',
    sidetext: 'mm',
    type: 'float',
    mode: 1,
    readonly: false,
    min: 0,
    max: 100,
    ...patch,
  }
}

describe('groupOptions', () => {
  it('groups by category and keeps first-seen order', () => {
    const groups = groupOptions([
      option({ key: 'a', category: 'Quality' }),
      option({ key: 'b', category: 'Speed' }),
      option({ key: 'c', category: 'Quality' }),
    ])
    expect(groups.map((g) => g.category)).toEqual(['Quality', 'Speed'])
    expect(groups[0].options.map((o) => o.key)).toEqual(['a', 'c'])
  })

  it('puts an option without a category into 其它', () => {
    expect(groupOptions([option({ category: '' })])[0].category).toBe('其它')
  })
})

describe('filterOptions', () => {
  const options = [
    option({ key: 'layer_height', label: 'Layer height' }),
    option({ key: 'sparse_infill_density', label: 'Sparse infill density', category: 'Strength', tooltip: 'Density of the infill' }),
  ]

  it('returns everything for an empty query', () => {
    expect(filterOptions(options, '   ')).toHaveLength(2)
  })

  it('matches the label case-insensitively', () => {
    expect(filterOptions(options, 'HEIGHT').map((o) => o.key)).toEqual(['layer_height'])
  })

  it('matches the key and the tooltip too', () => {
    expect(filterOptions(options, 'sparse').map((o) => o.key)).toEqual(['sparse_infill_density'])
    expect(filterOptions(options, 'each layer').map((o) => o.key)).toEqual(['layer_height'])
  })

  it('returns nothing when nothing matches', () => {
    expect(filterOptions(options, 'zzz')).toEqual([])
  })
})

describe('fieldKind', () => {
  it('maps the numeric and boolean types', () => {
    expect(fieldKind(option({ type: 'float' }))).toBe('number')
    expect(fieldKind(option({ type: 'int' }))).toBe('number')
    expect(fieldKind(option({ type: 'percent' }))).toBe('number')
    expect(fieldKind(option({ type: 'bool' }))).toBe('bool')
  })

  it('maps enum, text and points', () => {
    expect(fieldKind(option({ type: 'enum' }))).toBe('enum')
    expect(fieldKind(option({ type: 'string' }))).toBe('text')
    expect(fieldKind(option({ type: 'points' }))).toBe('points')
  })

  it('gives the vector types a semicolon text row instead of a dead end', () => {
    expect(fieldKind(option({ type: 'floats' }))).toBe('text')
    expect(fieldKind(option({ type: 'strings' }))).toBe('text')
    expect(fieldKind(option({ type: 'bools' }))).toBe('text')
  })

  it('reports the types it cannot edit rather than guessing', () => {
    expect(fieldKind(option({ type: 'other' }))).toBe('unsupported')
  })
})

describe('isVector', () => {
  it('is true for the plural config types', () => {
    expect(isVector(option({ type: 'floats' }))).toBe(true)
    expect(isVector(option({ type: 'strings' }))).toBe(true)
    expect(isVector(option({ type: 'floats_or_percents' }))).toBe(true)
  })

  it('is false for scalars', () => {
    expect(isVector(option({ type: 'float' }))).toBe(false)
  })
})

describe('parseValue', () => {
  it('parses numbers and rejects what is not one', () => {
    expect(parseValue(option({}), '0.25')).toBe(0.25)
    expect(parseValue(option({}), '')).toBeUndefined()
    expect(parseValue(option({}), 'abc')).toBeUndefined()
  })

  it('refuses an integer field holding a fraction', () => {
    expect(parseValue(option({ type: 'int' }), '2')).toBe(2)
    expect(parseValue(option({ type: 'int' }), '2.5')).toBeUndefined()
  })

  it('enforces the range the definition declares', () => {
    const bounded = option({ min: 0.05, max: 1 })
    expect(parseValue(bounded, '0.5')).toBe(0.5)
    expect(parseValue(bounded, '2')).toBeUndefined()
    expect(parseValue(bounded, '-1')).toBeUndefined()
  })

  it('accepts anything when the definition declares no range', () => {
    expect(parseValue(option({ min: 0, max: 0 }), '9999')).toBe(9999)
  })

  it('reads booleans the way the config serializer writes them', () => {
    expect(parseValue(option({ type: 'bool' }), '1')).toBe(true)
    expect(parseValue(option({ type: 'bool' }), 'false')).toBe(false)
    expect(parseValue(option({ type: 'bool' }), 'ON')).toBe(true)
  })

  it('keeps text as text, semicolons included', () => {
    expect(parseValue(option({ type: 'strings' }), 'PLA;PETG')).toBe('PLA;PETG')
  })

  it('keeps a float_or_percent as the string the config expects', () => {
    expect(parseValue(option({ type: 'float_or_percent' }), '50%')).toBe('50%')
  })
})

describe('formatValue', () => {
  it('joins vectors with semicolons', () => {
    expect(formatValue([1, 2, 3])).toBe('1;2;3')
  })

  it('shows booleans as 1 and 0', () => {
    expect(formatValue(true)).toBe('1')
    expect(formatValue(false)).toBe('0')
  })

  it('shows nothing for a missing value', () => {
    expect(formatValue(undefined)).toBe('')
    expect(formatValue(null)).toBe('')
  })

  it('passes strings and numbers through', () => {
    expect(formatValue('PLA')).toBe('PLA')
    expect(formatValue(0.2)).toBe('0.2')
  })
})
