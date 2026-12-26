// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// The only way the page talks to the host. Everything here is specified in
// docs/HLSD/web-ui-bridge.md: three channels (req/res, event, blob), one frame shape, the
// host's own error codes. Nothing in the UI may reach around this file.

export type Json = null | boolean | number | string | Json[] | { [key: string]: Json }

export interface HostError {
  code: number
  message: string
}

export interface ReadyInfo {
  v: number
  theme: 'light' | 'dark'
  locale: string
  capabilities: { name: string; face: string; implemented: string; thread: string }[]
}

type Frame =
  | { v: 1; kind: 'req'; id: number; method: string; params: Json }
  | { v: 1; kind: 'res'; id: number; ok: boolean; data?: Json; code?: number; message?: string }
  // `source` names the plugin an event came from; the host's own events leave it empty or absent.
  | { v: 1; kind: 'event'; topic: string; payload: Json; source?: string }

/** What a platform's webview gives us for "send a string out to the native side". */
interface Transport {
  send(text: string): void
  /** Resolves the bytes of a blob the host registered, or null if the host has none. */
  blob(token: string): Promise<ArrayBuffer | null> | null
}

const PROTOCOL_VERSION = 1
const DEFAULT_TIMEOUT_MS = 15000

function detectTransport(): Transport | null {
  // WebView2: a chrome.webview object with postMessage(string).
  const wv = (window as unknown as { chrome?: { webview?: { postMessage(m: string): void } } }).chrome
    ?.webview
  if (wv)
    return {
      send: (text) => wv.postMessage(text),
      blob: (token) => fetch(`app://blob/${token}`).then((r) => (r.ok ? r.arrayBuffer() : null)),
    }

  // WKWebView: window.webkit.messageHandlers.<name>.postMessage(string).
  const wk = (window as unknown as {
    webkit?: { messageHandlers?: Record<string, { postMessage(m: string): void }> }
  }).webkit?.messageHandlers?.orca
  if (wk)
    return {
      send: (text) => wk.postMessage(text),
      // WKWebView hands blobs over the same scheme once the handler is registered.
      blob: (token) => fetch(`app://blob/${token}`).then((r) => (r.ok ? r.arrayBuffer() : null)),
    }

  return null
}

let next_id = 1
const pending = new Map<number, { resolve(d: Json): void; reject(e: HostError): void; timer: number }>()
const subscribers = new Map<string, Set<(payload: Json, source: string) => void>>()
let transport: Transport | null = null
let ready_info: ReadyInfo | null = null

export function ready(): ReadyInfo | null {
  return ready_info
}

function dispatch(frame: Frame): void {
  if (frame.kind === 'res') {
    const waiter = pending.get(frame.id)
    if (!waiter)
      return // a reply to a call that already timed out; nothing to do but drop it
    pending.delete(frame.id)
    clearTimeout(waiter.timer)
    if (frame.ok)
      waiter.resolve(frame.data ?? null)
    else
      waiter.reject({ code: frame.code ?? -32603, message: frame.message ?? 'host error' })
    return
  }
  if (frame.kind === 'event') {
    const list = subscribers.get(frame.topic)
    if (!list)
      return
    for (const handler of list)
      handler(frame.payload, frame.source ?? '')
  }
}

/** Called by the host with each frame it sends. Exported so the native side has one entry point. */
export function receive(text: string): void {
  let frame: Frame
  try {
    frame = JSON.parse(text) as Frame
  } catch {
    return
  }
  dispatch(frame)
}

/** WebView2 exposes host -> page as a message event on window.chrome.webview. */
export function installHostChannel(): void {
  const wv = (window as unknown as { chrome?: { webview?: { addEventListener(t: string, f: (e: { data: string }) => void): void } } })
    .chrome?.webview
  if (wv)
    wv.addEventListener('message', (e) => receive(e.data))
}

export function call<T = Json>(method: string, params: Json = null, timeout_ms = DEFAULT_TIMEOUT_MS): Promise<T> {
  if (!transport)
    return Promise.reject({ code: -32001, message: 'no host: this page is running outside OrcaSlicer' })
  const id = next_id++
  const text = JSON.stringify({ v: PROTOCOL_VERSION, kind: 'req', id, method, params })
  return new Promise<T>((resolve, reject) => {
    const timer = window.setTimeout(() => {
      pending.delete(id)
      reject({ code: -32006, message: `timeout after ${timeout_ms} ms: ${method}` })
    }, timeout_ms)
    pending.set(id, { resolve: resolve as (d: Json) => void, reject, timer })
    transport!.send(text)
  })
}

/** Fire and forget: a page-originated event, e.g. a control click a plugin should hear. */
export function emit(topic: string, payload: Json): void {
  transport?.send(JSON.stringify({ v: PROTOCOL_VERSION, kind: 'event', topic, payload }))
}

export function on(topic: string, handler: (payload: Json, source: string) => void): () => void {
  let list = subscribers.get(topic)
  if (!list) {
    list = new Set()
    subscribers.set(topic, list)
  }
  list.add(handler)
  return () => {
    list!.delete(handler)
  }
}

export async function fetch_blob(token: string): Promise<ArrayBuffer | null> {
  return (await transport?.blob(token)) ?? null
}

/**
 * Connects to the host and completes the ui.ready handshake. In a plain browser (npm run dev
 * without the app) the mock host takes over, so the page can be developed without a rebuild.
 */
export async function connect(): Promise<ReadyInfo> {
  transport = detectTransport()
  installHostChannel()
  if (!transport) {
    const { installMockHost } = await import('./mock')
    transport = installMockHost()
  }
  ready_info = await call<ReadyInfo>('ui.ready', { v: PROTOCOL_VERSION })
  return ready_info
}
