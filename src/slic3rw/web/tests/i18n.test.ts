// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

import { describe, expect, it } from 'vitest'
import {
  LOCALES,
  authoredMessages,
  detectLocale,
  formatMessage,
  loadDictionary,
  loadLocale,
  locales,
  messageKeys,
  messages,
  translate,
  translateText,
} from '../src/lib/i18n'

describe('detectLocale', () => {
  it('takes the first language it can serve', () => {
    expect(detectLocale(['fr-FR', 'en-GB'])).toBe('fr')
    expect(detectLocale(['xx-YY', 'ja-JP'])).toBe('ja')
  })

  it('sends every Chinese tag to the right side of the strait', () => {
    for (const tag of ['zh', 'zh-CN', 'zh-Hans', 'zh-SG']) expect(detectLocale([tag])).toBe('zh-CN')
    for (const tag of ['zh-TW', 'zh-HK', 'zh-Hant', 'zh-MO']) expect(detectLocale([tag])).toBe('zh-TW')
  })

  it('treats every Portuguese tag as Brazilian', () => {
    expect(detectLocale(['pt'])).toBe('pt-BR')
    expect(detectLocale(['pt-PT'])).toBe('pt-BR')
  })

  it('matches tags case-insensitively and accepts the underscore form', () => {
    expect(detectLocale(['ZH-cn'])).toBe('zh-CN')
    expect(detectLocale(['pt_BR'])).toBe('pt-BR')
  })

  it('falls back when nothing matches', () => {
    expect(detectLocale([], 'en-US')).toBe('en-US')
    expect(detectLocale(['kl-GL'], 'zh-CN')).toBe('zh-CN')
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
  it('tells the two authored tables apart', () => {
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

  it('falls back to English for a language that has not been loaded', () => {
    expect(translate('ja', 'topbar.slice')).toBe('Slice')
  })
})

describe('the generated catalogs', () => {
  it('answer in the language once loaded, and only then', async () => {
    expect(messages('ja')).toEqual({})
    await loadLocale('ja')
    expect(translate('ja', 'topbar.slice')).not.toBe('Slice')
    expect(translate('ja', 'no.such.key')).toBe('no.such.key')
  })

  it('never invent a key the authored table does not have', async () => {
    const keys = new Set(messageKeys())
    for (const id of locales()) {
      await loadLocale(id)
      for (const key of Object.keys(messages(id))) expect(keys.has(key), `${id} ${key}`).toBe(true)
    }
  })

  it('keep every entry non-empty and free of raw format markers', async () => {
    for (const id of locales()) {
      await loadLocale(id)
      for (const [key, value] of Object.entries(messages(id))) {
        expect(value.trim(), `${id} ${key}`).not.toBe('')
        expect(value.includes('%1%'), `${id} ${key}`).toBe(false)
      }
    }
  })

  it('translate the words the wx GUI already has, in every language', async () => {
    for (const id of locales()) {
      await loadLocale(id)
      if (id === 'en-US') continue
      // A language is allowed to keep a technical term in English; it is not allowed to have been
      // generated empty. Award the pass on the shared vocabulary as a whole, not on one word.
      const translated = messageKeys().filter((key) => {
        const english = authoredMessages('en-US')[key]
        const value = messages(id)[key]
        return value !== undefined && value !== english
      })
      expect(translated.length, `${id} translated ${translated.length}`).toBeGreaterThan(40)
    }
  })

  it('cover the extrusion roles, so no legend falls back to an enum name', async () => {
    for (const id of locales()) {
      await loadLocale(id)
      if (id === 'en-US') continue
      expect(translate(id, 'role.external_perimeter'), id).not.toBe('role.external_perimeter')
    }
  })
})

describe('the settings dictionary', () => {
  it('translates option text the service sends in English', async () => {
    await loadDictionary('de')
    await loadDictionary('zh-CN')
    expect(translateText('de', 'Layer height')).toBe('Schichthöhe')
    expect(translateText('zh-CN', 'Layer height')).toBe('层高')
  })

  it('leaves English alone, and unknown text unchanged', async () => {
    expect(translateText('en-US', 'Layer height')).toBe('Layer height')
    expect(translateText('de', 'a sentence nobody translated')).toBe('a sentence nobody translated')
  })

  it('never substitutes an entry whose translation expects format markers', async () => {
    await loadDictionary('de')
    // `Parsing error at line %1%: %2%` is a sentence with two arguments upstream; the service never
    // sends text carrying arguments, so an entry like that must not be used at all.
    const arguing = 'Parsing error at line %1%: %2%'
    expect(translateText('de', arguing)).toBe(arguing)

    // A tooltip that merely talks about percentages is a normal sentence and must still translate.
    const percent =
      'Default line width if other line widths are set to 0. If expressed as a %, it will be computed over the nozzle diameter.'
    expect(translateText('de', percent)).not.toBe(percent)
    expect(translateText('de', percent)).not.toContain('%1%')
  })
})

describe('the two authored tables', () => {
  it('have exactly the same keys', () => {
    const zh = Object.keys(authoredMessages('zh-CN')).sort()
    const en = Object.keys(authoredMessages('en-US')).sort()
    expect(en).toEqual(zh)
  })

  it('have no empty message', () => {
    for (const locale of ['zh-CN', 'en-US']) {
      for (const [key, value] of Object.entries(authoredMessages(locale))) {
        expect(value.trim(), `${locale} ${key}`).not.toBe('')
      }
    }
  })

  it('keep the same placeholders in both languages', () => {
    const placeholders = (text: string) => (text.match(/\{(\w+)\}/g) ?? []).sort()
    for (const key of messageKeys()) {
      expect(placeholders(authoredMessages('en-US')[key]), key).toEqual(
        placeholders(authoredMessages('zh-CN')[key]),
      )
    }
  })

  it('offer a label for every locale id', () => {
    expect(LOCALES.map((item) => item.id)).toEqual(locales())
    for (const item of LOCALES) expect(item.label).not.toBe('')
    // The two authored languages come first; the rest come from the generated catalog.
    expect(locales().slice(0, 2)).toEqual(['zh-CN', 'en-US'])
    expect(locales().length).toBeGreaterThanOrEqual(20)
  })
})
