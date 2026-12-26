// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// One locale for the whole studio, shared by every component and by the workbench's log lines.
//
// The initial value is what the user picked last time, then the browser's preference, then Chinese —
// the app ships with Chinese as the authored language, so an unknown browser gets the language the
// message tables were written in rather than a half-familiar English one.

import { ref } from 'vue'
import { detectLocale, translate, type Locale } from '../lib/i18n'

const STORAGE_KEY = 'slic3rw.locale'

function stored(): Locale | null {
  try {
    const value = localStorage.getItem(STORAGE_KEY)
    return value === 'zh-CN' || value === 'en-US' ? value : null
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
      : (navigator.languages?.length ? navigator.languages : [navigator.language])
  return detectLocale(tags, 'zh-CN')
}

const locale = ref<Locale>(preferred())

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
}

/** Translate in the current locale. Reads the ref, so a template using it re-renders on a switch. */
export function t(key: string, params?: Record<string, string | number>): string {
  return translate(locale.value, key, params)
}

/** The label of an extrusion role. The service sends the enum name; the table holds the words. */
export function roleLabel(name: string): string {
  const key = `role.${name}`
  const label = translate(locale.value, key)
  return label === key ? name : label
}

export function useI18n() {
  return { locale, t, setLocale, roleLabel }
}
