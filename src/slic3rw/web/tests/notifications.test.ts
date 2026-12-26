// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// The notification centre is the only way a message reaches the user, so its rules are worth pinning
// down: what expires, what waits, how many are kept, and that an action button runs once.
import { beforeEach, describe, expect, it, vi } from 'vitest'
import {
  closeDialog,
  dialogs,
  dismissToast,
  error,
  info,
  openDialog,
  resetNotifications,
  runDialogAction,
  success,
  toast,
  toasts,
  warning,
} from '../src/lib/notifications'

describe('the notification centre', () => {
  beforeEach(() => {
    resetNotifications()
    vi.useRealTimers()
  })

  it('stacks toasts instead of replacing them', () => {
    info('one')
    info('two')
    expect(toasts.value.map((item) => item.message)).toEqual(['one', 'two'])
  })

  it('keeps only the newest few, so a burst cannot cover the window', () => {
    for (let i = 0; i < 8; i++) info(`m${i}`)
    expect(toasts.value).toHaveLength(4)
    expect(toasts.value.at(-1)?.message).toBe('m7')
  })

  it('carries a level that decides how it is drawn', () => {
    success('saved')
    warning('careful')
    error('broke')
    expect(toasts.value.map((item) => item.level)).toEqual(['success', 'warning', 'error'])
  })

  it('gives an error longer on screen than routine news', () => {
    info('routine')
    error('bad')
    expect(toasts.value[1].timeout).toBeGreaterThan(toasts.value[0].timeout)
  })

  it('expires on its own after the timeout it promised', () => {
    vi.useFakeTimers()
    toast('info', 'gone soon', { timeout: 1000 })
    expect(toasts.value).toHaveLength(1)
    vi.advanceTimersByTime(1001)
    expect(toasts.value).toHaveLength(0)
  })

  it('keeps a toast with timeout 0 until it is dismissed', () => {
    vi.useFakeTimers()
    toast('info', 'sticky', { timeout: 0 })
    vi.advanceTimersByTime(60_000)
    expect(toasts.value).toHaveLength(1)
    dismissToast(toasts.value[0].id)
    expect(toasts.value).toHaveLength(0)
  })

  it('opens one dialog and hands it a single closing button by default', () => {
    openDialog('no output directory', { level: 'error' })
    expect(dialogs.value).toHaveLength(1)
    expect(dialogs.value[0].level).toBe('error')
    expect(dialogs.value[0].actions).toHaveLength(1)
  })

  it('closes a dialog before running its action, so the action may open another', () => {
    const seen: string[] = []
    const id = openDialog('overwrite?', {
      actions: [
        { label: 'cancel', run: () => seen.push('cancel') },
        { label: 'overwrite', kind: 'danger', run: () => seen.push(`overwrite:${dialogs.value.length}`) },
      ],
    })
    runDialogAction(id, 1)
    expect(dialogs.value).toHaveLength(0)
    expect(seen).toEqual(['overwrite:0'])
  })

  it('ignores an action on a dialog that is already gone', () => {
    const id = openDialog('twice?', { actions: [{ label: 'ok', run: () => {} }] })
    closeDialog(id)
    expect(() => runDialogAction(id, 0)).not.toThrow()
  })

  it('does not let one dialog hide another', () => {
    openDialog('first')
    openDialog('second')
    expect(dialogs.value).toHaveLength(2)
    expect(dialogs.value[0].message).toBe('first')
  })
})
