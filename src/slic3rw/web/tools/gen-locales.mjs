// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// Seeds the studio's per-language message catalogs from the catalogs this repository already ships.
//
// `localization/i18n/<lang>/OrcaSlicer_<lang>.po` is what the wx GUI is translated from, maintained by
// the upstream community. Its msgids are English, and so are the studio's own English messages, so every
// message whose wording already exists upstream — page tab names, "Slice", "Extrude", the wall and infill
// names — can reuse a translation somebody actually reviewed instead of one this script invented.
//
// What upstream does not have (sentences only this shell says: "The last plate cannot be deleted") stays
// out of the catalog and renders in English at runtime. A missing entry is visible as English, never as a
// broken placeholder or an empty label.
//
//   node web/tools/gen-locales.mjs           # writes src/locales/*.json + src/locales/catalog.ts
//   node web/tools/gen-locales.mjs --check   # exits 1 if the generated files are stale

import { readFileSync, readdirSync, existsSync, writeFileSync, mkdirSync } from 'node:fs'
import { dirname, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'

const here = dirname(fileURLToPath(import.meta.url))
const webRoot = resolve(here, '..')
const repoRoot = resolve(webRoot, '..', '..', '..')
const poRoot = join(repoRoot, 'localization', 'i18n')
const outRoot = join(webRoot, 'src', 'locales')

/** Languages the studio offers beyond the two it is authored in, with their native names. `po` is the
 *  directory under localization/i18n; `id` is what the UI stores, in BCP 47 shape. */
const LANGUAGES = [
  { id: 'ca', po: 'ca', label: 'Català' },
  { id: 'cs', po: 'cs', label: 'Čeština' },
  { id: 'de', po: 'de', label: 'Deutsch' },
  { id: 'es', po: 'es', label: 'Español' },
  { id: 'eu', po: 'eu', label: 'Euskara' },
  { id: 'fr', po: 'fr', label: 'Français' },
  { id: 'hu', po: 'hu', label: 'Magyar' },
  { id: 'it', po: 'it', label: 'Italiano' },
  { id: 'ja', po: 'ja', label: '日本語' },
  { id: 'ko', po: 'ko', label: '한국어' },
  { id: 'lt', po: 'lt', label: 'Lietuvių' },
  { id: 'nl', po: 'nl', label: 'Nederlands' },
  { id: 'pl', po: 'pl', label: 'Polski' },
  { id: 'pt-BR', po: 'pt_BR', label: 'Português (Brasil)' },
  { id: 'ru', po: 'ru', label: 'Русский' },
  { id: 'sv', po: 'sv', label: 'Svenska' },
  { id: 'th', po: 'th', label: 'ไทย' },
  { id: 'tr', po: 'tr', label: 'Türkçe' },
  { id: 'uk', po: 'uk', label: 'Українська' },
  { id: 'vi', po: 'vi', label: 'Tiếng Việt' },
  { id: 'zh-TW', po: 'zh_TW', label: '繁體中文' },
]

/** Languages that also get a dictionary for text the *service* sends in English — the option labels,
 *  tooltips and category names of the settings tree, which are msgids of the same catalogs. zh-CN is in
 *  here even though its own messages are authored: the service still answers in English, so a Chinese
 *  page needs the dictionary to show 层高 instead of "Layer height". */
const DICTIONARY_LANGUAGES = [
  { id: 'zh-CN', po: 'zh_CN' },
  ...LANGUAGES.map(({ id, po }) => ({ id, po })),
]

/** Reads the tables out of i18n.ts. The English text is the msgid to look up, so the two cannot drift:
 *  a message that changes wording here simply stops matching its upstream translation. */
function readTables() {
  const source = readFileSync(join(webRoot, 'src', 'lib', 'i18n.ts'), 'utf8')
  const block = (name) => {
    const start = source.indexOf(`const ${name}: MessageTable = {`)
    if (start < 0) throw new Error(`no ${name} table in i18n.ts`)
    const end = source.indexOf('\n}', start)
    return source.slice(start, end)
  }
  const parse = (text) =>
    [...text.matchAll(/'([\w.]+)':\s*'((?:[^'\\]|\\.)*)'/g)].map((m) => [m[1], m[2]])
  return { zh: parse(block('ZH')), en: parse(block('EN')) }
}

/** A .po file as msgid -> msgstr. Fuzzy entries are skipped (translators marked them as not to be used),
 *  plural forms are skipped (the shell has no plural entries), and an entry carrying a msgctxt only wins
 *  when no context-free entry has the same msgid — the catalog documents the context-free sense as the
 *  common one, and that is the sense a shell message means. */
function parsePo(path) {
  const text = readFileSync(path, 'utf8')
  const plain = new Map()
  const contextual = new Map()
  for (const block of text.split(/\n\s*\n/)) {
    const lines = block.split(/\r?\n/)
    if (lines.some((line) => line.startsWith('#,') && line.includes('fuzzy'))) continue
    const ids = []
    const strs = []
    let ctx = null
    let field = null
    let plural = false
    for (const line of lines) {
      const trimmed = line.trim()
      try {
        if (trimmed.startsWith('msgctxt ')) {
          field = 'ctx'
          ctx = JSON.parse(trimmed.slice(8))
        } else if (trimmed.startsWith('msgid_plural ')) {
          field = 'idp'
          plural = true
        } else if (trimmed.startsWith('msgid ')) {
          field = 'id'
          ids.push(JSON.parse(trimmed.slice(6)))
        } else if (trimmed.startsWith('msgstr ')) {
          field = 'str'
          strs.push(JSON.parse(trimmed.slice(7)))
        } else if (trimmed.startsWith('msgstr[')) {
          field = 'str'
        } else if (trimmed.startsWith('"') && field) {
          const chunk = JSON.parse(trimmed)
          if (field === 'id') ids[ids.length - 1] += chunk
          else if (field === 'str' && strs.length) strs[strs.length - 1] += chunk
        }
      } catch {
        // A line this parser does not understand costs one translation, not the run.
      }
    }
    const id = ids[0]
    const str = strs[0]
    if (plural || !id || !str) continue
    const target = ctx === null ? plain : contextual
    if (!target.has(id) || !target.get(id)) target.set(id, str)
  }
  for (const [id, str] of contextual) if (!plain.has(id)) plain.set(id, str)
  return plain
}

/** Placeholders. The shell writes `{name}`; the catalogs write `%1%` (boost::format) in the order the
 *  English sentence has them. An entry is only usable when the two disagree about nothing: same count,
 *  and no stray `%` left over. Anything else keeps the English text, because a half-substituted format
 *  string in the UI is worse than an untranslated one. */
export function placeholders(text) {
  return [...text.matchAll(/\{(\w+)\}/g)].map((m) => m[1])
}

export function applyTranslation(source, translated) {
  const names = placeholders(source)
  if (names.length === 0) return translated.includes('%') ? null : translated
  const slots = [...translated.matchAll(/%(\d+)\$?%?|%(\d+)%/g)]
  const usesPositional = /%\d+%/.test(translated)
  if (!usesPositional) return translated.includes('%') ? null : null
  if (slots.length !== names.length) return null
  let out = translated
  for (let i = 0; i < names.length; i++) out = out.replace(`%${i + 1}%`, `{${names[i]}}`)
  return out.includes('%') ? null : out
}

function build() {
  const { zh, en } = readTables()
  if (en.length !== zh.length) throw new Error(`EN has ${en.length} keys, ZH has ${zh.length}`)

  const files = new Map()
  const dictionaries = new Map()
  const report = []
  for (const language of LANGUAGES) {
    const path = join(poRoot, language.po, `OrcaSlicer_${language.po}.po`)
    if (!existsSync(path)) {
      report.push({ id: language.id, kept: 0, note: 'no catalog in localization/i18n' })
      continue
    }
    const po = parsePo(path)
    const out = {}
    for (const [key, text] of en) {
      const translated = po.get(text)
      if (translated === undefined || translated === text) continue
      const mapped = applyTranslation(text, translated)
      if (mapped === null) continue
      if (mapped.trim() === '') continue
      out[key] = mapped
    }
    files.set(language.id, out)
    report.push({ id: language.id, kept: Object.keys(out).length, of: en.length })
  }

  for (const language of DICTIONARY_LANGUAGES) {
    const path = join(poRoot, language.po, `OrcaSlicer_${language.po}.po`)
    if (!existsSync(path)) continue
    // The dictionary keeps every entry as it stands: the keys are English msgids the service may send,
    // and the shell cannot know in advance which of them the current preset will ask for. Values keep
    // their `%1%` markers — the service's text carries no such markers, and a value that has them is
    // dropped at lookup time rather than shown half-substituted.
    dictionaries.set(language.id, parsePo(path))
  }

  const json = new Map()
  for (const [id, table] of files) {
    const sorted = Object.fromEntries(Object.entries(table).sort(([a], [b]) => a.localeCompare(b)))
    json.set(join(outRoot, `${id}.json`), JSON.stringify(sorted, null, 2) + '\n')
  }
  for (const [id, table] of dictionaries) {
    const sorted = Object.fromEntries([...table].sort(([a], [b]) => a.localeCompare(b)))
    json.set(join(outRoot, `labels.${id}.json`), JSON.stringify(sorted) + '\n')
  }
  const catalog = `// Generated by web/tools/gen-locales.mjs — do not edit by hand.
// \`node web/tools/gen-locales.mjs\` rewrites this file and the JSON next to it from
// localization/i18n/<lang>/OrcaSlicer_<lang>.po.

export interface LocaleEntry {
  id: string
  label: string
}

/** Offered languages beyond the two the shell is authored in, in the order the combo lists them. */
export const GENERATED_LOCALES: LocaleEntry[] = [
${LANGUAGES.map((l) => `  { id: '${l.id}', label: '${l.label}' },`).join('\n')}
]

/** One chunk per language: a studio opened in German never downloads Japanese. */
export const LOCALE_LOADERS: Record<string, () => Promise<{ default: Record<string, string> }>> = {
${LANGUAGES.filter((l) => files.has(l.id))
  .map((l) => `  '${l.id}': () => import('./${l.id}.json'),`)
  .join('\n')}
}

/** The settings dictionary: English msgid -> translation, straight from the upstream catalog, for text
 *  the service sends untranslated (option labels, tooltips, categories). One chunk per language, loaded
 *  the first time a settings page is shown. */
export const LABEL_LOADERS: Record<string, () => Promise<{ default: Record<string, string> }>> = {
${DICTIONARY_LANGUAGES.filter((l) => dictionaries.has(l.id))
  .map((l) => `  '${l.id}': () => import('./labels.${l.id}.json'),`)
  .join('\n')}
}
`
  json.set(join(outRoot, 'catalog.ts'), catalog)

  const check = process.argv.includes('--check')
  let stale = false
  mkdirSync(outRoot, { recursive: true })
  for (const [path, content] of json) {
    const current = existsSync(path) ? readFileSync(path, 'utf8') : null
    if (current === content) continue
    stale = true
    if (!check) writeFileSync(path, content)
    else console.error(`stale: ${path}`)
  }

  const total = [...files.values()].reduce((n, table) => n + Object.keys(table).length, 0)
  console.log(`languages: ${files.size} + zh-CN/en-US authored, messages per language: ${en.length}`)
  for (const row of report)
    console.log(
      `  ${row.id.padEnd(6)} ${String(row.kept).padStart(3)} translated${row.note ? ` (${row.note})` : ''}`,
    )
  console.log(`covered entries written: ${total}`)
  if (check && stale) process.exit(1)
}

if (process.argv[1] && process.argv[1].endsWith('gen-locales.mjs')) build()
