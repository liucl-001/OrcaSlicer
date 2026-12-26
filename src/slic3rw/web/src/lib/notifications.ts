// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.
//
// The one place a message reaches the user.
//
// Every page needs to say "saved", "the machine refused that", "another window changed your settings",
// and the GUI says all of those in one voice: a toast that goes away by itself, or a dialog that waits
// for an answer. If each panel built its own banner, two panels would drift apart in wording, in whether
// the message interrupts, and in whether it is translated at all — so they all come through here, and
// one component draws them.
//
// Two kinds, on purpose:
//   - a toast is news. It is shown near the corner, expires, and never blocks anything.
//   - a dialog is a decision or a failure the user must see. It waits for a click.
// Both are queues, so a burst of messages stacks instead of overwriting the previous one.
import { ref } from 'vue'

export type NoticeLevel = 'info' | 'success' | 'warning' | 'error'

export interface NoticeAction {
  label: string
  kind?: 'default' | 'primary' | 'danger'
  /** Called when the button is pressed; the dialog closes first, then this runs. */
  run: () => void
}

export interface Toast {
  id: number
  level: NoticeLevel
  title: string
  message: string
  /** Milliseconds before it goes away; 0 keeps it until dismissed. */
  timeout: number
}

export interface Dialog {
  id: number
  level: NoticeLevel
  title: string
  message: string
  actions: NoticeAction[]
}

/** How many toasts are kept: older ones drop off instead of pushing the layout around. */
const MAX_TOASTS = 4

export const toasts = ref<Toast[]>([])
export const dialogs = ref<Dialog[]>([])

let nextId = 1

export interface ToastOptions {
  title?: string
  timeout?: number
}

export function toast(level: NoticeLevel, message: string, options: ToastOptions = {}): number {
  const id = nextId++
  // An error is worth reading, so it lingers; routine news is gone in a few seconds.
  const timeout = options.timeout ?? (level === 'error' ? 8000 : level === 'warning' ? 6000 : 4000)
  toasts.value = [...toasts.value, { id, level, title: options.title ?? '', message, timeout }].slice(-MAX_TOASTS)
  if (timeout > 0) setTimeout(() => dismissToast(id), timeout)
  return id
}

export function dismissToast(id: number) {
  toasts.value = toasts.value.filter((item) => item.id !== id)
}

export function info(message: string, options?: ToastOptions) {
  return toast('info', message, options)
}

export function success(message: string, options?: ToastOptions) {
  return toast('success', message, options)
}

export function warning(message: string, options?: ToastOptions) {
  return toast('warning', message, options)
}

/** A failure the user did not ask to confirm: it appears as a toast, and the log keeps the detail. */
export function error(message: string, options?: ToastOptions) {
  return toast('error', message, options)
}

export interface DialogOptions {
  level?: NoticeLevel
  title?: string
  /** Defaults to a single "close" button, which is the usual case for a failure. */
  actions?: NoticeAction[]
  /** Label of that single button; ignored when actions are given. */
  closeLabel?: string
}

/** Asks the user something, or reports a failure that must not slide by unseen. */
export function openDialog(message: string, options: DialogOptions = {}): number {
  const id = nextId++
  const actions = options.actions?.length
    ? options.actions
    : [{ label: options.closeLabel ?? 'OK', kind: 'primary' as const, run: () => {} }]
  dialogs.value = [...dialogs.value, { id, level: options.level ?? 'info', title: options.title ?? '', message, actions }]
  return id
}

export function closeDialog(id: number) {
  dialogs.value = dialogs.value.filter((item) => item.id !== id)
}

/** Runs one of a dialog's buttons: closes it first, so the action may open another one. */
export function runDialogAction(id: number, index: number) {
  const dialog = dialogs.value.find((item) => item.id === id)
  closeDialog(id)
  dialog?.actions[index]?.run()
}

/** Test seam: drops everything queued, so one test cannot see another's messages. */
export function resetNotifications() {
  toasts.value = []
  dialogs.value = []
  nextId = 1
}
