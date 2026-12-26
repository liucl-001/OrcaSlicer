// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// One locale for the whole studio, shared by every component and by the workbench's log lines.
//
// The initial value is what the user picked last time, then the browser's preference, then Chinese —
// the app ships with Chinese as the authored language, so an unknown browser gets the language the
// message tables were written in rather than a half-familiar English one.
//
// Languages other than the two authored ones arrive as separate chunks. `loading` tracks that: a page
// that switches to Japanese shows its English fallback for the few milliseconds the chunk takes, and
// re-renders when it lands, because every table read goes through the reactive `state` below.

import { ref } from 'vue'
import {
  detectLocale,
  loadDictionary,
  loadLocale,
  translate,
  translateText,
  type Locale,
} from '../lib/i18n'

const STORAGE_KEY = 'slic3rw.locale'

function stored(): Locale | null {
  try {
    const value = localStorage.getItem(STORAGE_KEY)
    return value && value.length < 20 ? value : null
  } catch {
    return null
  }
}

function preferred(): Locale {
  const saved = stored()
  if (saved) return saved
  const tags =
    typeof navigator === 'undefined'
      ? []
      : navigator.languages?.length
        ? navigator.languages
        : [navigator.language]
  return detectLocale(tags, 'zh-CN')
}

const locale = ref<Locale>(preferred())
const loading = ref(false)
/** Bumped whenever a chunk lands, so every `t()` call re-renders with the new table. */
const revision = ref(0)

export function currentLocale(): Locale {
  return locale.value
}

export function setLocale(next: Locale): void {
  locale.value = next
  try {
    localStorage.setItem(STORAGE_KEY, next)
  } catch {
    // A blocked storage only costs the choice across reloads; the running session keeps it.
  }
  if (typeof document !== 'undefined') document.documentElement.lang = next
  void ensure(next)
}

/** Fetches whatever the locale still needs; safe to call repeatedly. */
export async function ensure(next: Locale): Promise<void> {
  loading.value = true
  try {
    await loadLocale(next)
    revision.value++
  } catch {
    // A chunk that fails to load leaves the English fallback in place; nothing to undo.
  } finally {
    loading.value = false
  }
}

/** The settings dictionary on its own, for the pages that show service-sent text. */
export async function ensureDictionary(next: Locale = locale.value): Promise<void> {
  try {
    await loadDictionary(next)
    revision.value++
  } catch {
    // Same as above: the English text stays.
  }
}

/** Translate in the current locale. Reads refs, so a template using it re-renders on a switch or on a
 *  chunk arriving. */
export function t(key: string, params?: Record<string, string | number>): string {
  void revision.value
  return translate(locale.value, key, params)
}

/** Translate text the service sent in English (option labels, tooltips, categories). */
export function td(text: string): string {
  void revision.value
  return translateText(locale.value, text)
}

/** The label of an extrusion role. The service sends the enum name; the table holds the words. */
export function roleLabel(name: string): string {
  const key = `role.${name}`
  const label = t(key)
  return label === key ? name : label
}

export function useI18n() {
  return { locale, loading, t, td, setLocale, ensure, ensureDictionary, roleLabel }
}
