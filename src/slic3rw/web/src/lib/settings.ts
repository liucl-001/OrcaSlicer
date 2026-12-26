// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// The settings pages (Global / Materials / Printer) are one component driven by the option metadata
// the service publishes. Everything that decides what a row looks like and what a typed value means
// lives here, so it can be tested without a DOM: grouping by category, searching, and turning the
// text in an input back into the typed value the config expects.

import type { PresetOption } from './slicer'

export interface OptionGroup {
  category: string
  options: PresetOption[]
}

/** Options grouped by the `category` ConfigOptionDef carries, in the order the definitions list
 *  them — which is the order the wx settings tree shows, since it walks the same list. */
export function groupOptions(options: PresetOption[], otherLabel = '其它'): OptionGroup[] {
  const groups: OptionGroup[] = []
  const index = new Map<string, OptionGroup>()
  for (const option of options) {
    const category = option.category || otherLabel
    let group = index.get(category)
    if (!group) {
      group = { category, options: [] }
      index.set(category, group)
      groups.push(group)
    }
    group.options.push(option)
  }
  return groups
}

/** Case-insensitive search over what a person can actually see or type: the label, the key, the
 *  full label and the tooltip. An empty query matches everything. */
export function filterOptions(options: PresetOption[], query: string): PresetOption[] {
  const needle = query.trim().toLowerCase()
  if (!needle) return options
  return options.filter((option) =>
    [option.label, option.key, option.full_label ?? '', option.tooltip, option.category]
      .join('\n')
      .toLowerCase()
      .includes(needle),
  )
}

/** Which editor a row needs. The service reports the config's own type names (ConfigOptionType);
 *  this maps them to the four shapes a web form has to draw. */
export type FieldKind = 'number' | 'text' | 'bool' | 'enum' | 'points' | 'unsupported'

export function fieldKind(option: PresetOption): FieldKind {
  switch (option.type) {
    case 'float':
    case 'int':
    case 'percent':
      return 'number'
    case 'bool':
      return 'bool'
    case 'enum':
      return 'enum'
    case 'string':
      return 'text'
    case 'point':
    case 'points':
    case 'point3':
      return 'points'
    case 'float_or_percent':
      return 'text'
    // A per-extruder / per-object option is one line of values separated by semicolons, which is
    // exactly how the config serializes it, so a text row round-trips without a bespoke widget.
    case 'floats':
    case 'ints':
    case 'percents':
    case 'strings':
    case 'bools':
    case 'floats_or_percents':
      return 'text'
    default:
      return 'unsupported'
  }
}

/** True when the row holds several values at once (per extruder, per object). Those keep their raw
 *  text and go back as a semicolon list, which is exactly what the config's serializer expects. */
export function isVector(option: PresetOption): boolean {
  return option.type.endsWith('s') || option.type === 'floats_or_percents'
}

const TRUE = ['1', 'true', 'yes', 'on']

/** Text from an input → the value a JSON-RPC patch carries. Returns undefined when the text is not
 *  a usable value, which the caller shows as "no change" instead of writing garbage into the config. */
export function parseValue(option: PresetOption, raw: string, multiple = false): string | number | boolean | undefined {
  const text = raw.trim()
  if (option.type === 'bool') return TRUE.includes(text.toLowerCase())
  if (multiple || isVector(option)) return text
  if (fieldKind(option) !== 'number') return text
  const number = Number(text)
  if (text === '' || !Number.isFinite(number)) return undefined
  if (option.type === 'int' && !Number.isInteger(number)) return undefined
  if (option.min !== 0 || option.max !== 0) {
    if (number < option.min || number > option.max) return undefined
  }
  return number
}

/** A config value as the row shows it. Vectors come back as one line of its values, which is both
 *  how the wx spin controls read and how the value has to be typed back in. */
export function formatValue(value: unknown): string {
  if (value === null || value === undefined) return ''
  if (Array.isArray(value)) return value.join(';')
  if (typeof value === 'boolean') return value ? '1' : '0'
  return String(value)
}
