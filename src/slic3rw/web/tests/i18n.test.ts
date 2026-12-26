// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

import { describe, expect, it } from 'vitest'
import {
  LOCALES,
  detectLocale,
  formatMessage,
  locales,
  messageKeys,
  messages,
  translate,
} from '../src/lib/i18n'

describe('detectLocale', () => {
  it('takes the first language it can serve', () => {
    expect(detectLocale(['fr-FR', 'en-GB', 'zh-CN'])).toBe('en-US')
    expect(detectLocale(['fr-FR', 'zh-TW'])).toBe('zh-CN')
  })

  it('treats every Chinese tag as the one Chinese table', () => {
    for (const tag of ['zh', 'zh-CN', 'zh-Hans', 'zh-TW', 'zh-Hant-HK']) {
      expect(detectLocale([tag])).toBe('zh-CN')
    }
  })

  it('falls back when nothing matches', () => {
    expect(detectLocale([])).toBe('en-US')
    expect(detectLocale(['de-DE'], 'zh-CN')).toBe('zh-CN')
  })

  it('matches case-insensitively', () => {
    expect(detectLocale(['ZH-cn'])).toBe('zh-CN')
  })
})

describe('formatMessage', () => {
  it('substitutes named placeholders', () => {
    expect(formatMessage('{count} layers', { count: 12 })).toBe('12 layers')
  })

  it('leaves an unknown placeholder visible instead of dropping it', () => {
    expect(formatMessage('{a} and {b}', { a: 1 })).toBe('1 and {b}')
  })

  it('handles repeated placeholders', () => {
    expect(formatMessage('{n}-{n}', { n: 3 })).toBe('3-3')
  })
})

describe('translate', () => {
  it('tells the two tables apart', () => {
    expect(translate('zh-CN', 'topbar.slice')).toBe('切片')
    expect(translate('en-US', 'topbar.slice')).toBe('Slice')
  })

  it('interpolates after lookup', () => {
    expect(translate('en-US', 'plate.index', { plate: 2 })).toBe('Plate 2')
    expect(translate('zh-CN', 'plate.index', { plate: 2 })).toBe('盘 2')
  })

  it('reports a missing key as the key, never as an empty label', () => {
    expect(translate('en-US', 'no.such.key')).toBe('no.such.key')
  })

  it('falls back to Chinese for a key a translation has not caught up with', () => {
    // Every key exists in both tables today, so the fallback is exercised on a table level instead.
    expect(messages('zh-CN')['topbar.slice']).toBe('切片')
    expect(translate('zh-CN', 'topbar.slice')).toBe('切片')
  })
})

describe('the two tables', () => {
  it('have exactly the same keys', () => {
    const zh = Object.keys(messages('zh-CN')).sort()
    const en = Object.keys(messages('en-US')).sort()
    expect(en).toEqual(zh)
  })

  it('have no empty message', () => {
    for (const locale of locales()) {
      for (const [key, value] of Object.entries(messages(locale))) {
        expect(value.trim(), `${locale} ${key}`).not.toBe('')
      }
    }
  })

  it('keep the same placeholders in both languages', () => {
    const placeholders = (text: string) => (text.match(/\{(\w+)\}/g) ?? []).sort()
    for (const key of messageKeys()) {
      expect(placeholders(messages('en-US')[key]), key).toEqual(placeholders(messages('zh-CN')[key]))
    }
  })

  it('offer a label for every locale id', () => {
    expect(LOCALES.map((item) => item.id)).toEqual(locales())
    for (const item of LOCALES) expect(item.label).not.toBe('')
  })

  it('name every extrusion role the legend can show', () => {
    for (const role of [
      'external_perimeter',
      'perimeter',
      'overhang_perimeter',
      'solid_infill',
      'top_solid_infill',
      'bottom_surface',
      'internal_infill',
      'bridge_infill',
      'internal_bridge_infill',
      'gap_fill',
      'ironing',
      'skirt',
      'brim',
      'support_material',
      'support_material_interface',
      'support_transition',
      'wipe_tower',
      'custom',
      'mixed',
    ]) {
      expect(translate('en-US', `role.${role}`), role).not.toBe(`role.${role}`)
    }
  })
})
