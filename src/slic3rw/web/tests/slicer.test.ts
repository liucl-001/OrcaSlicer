// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// The client is the page's only route to the program, so its framing and error handling are checked
// here: a JSON-RPC error that arrives as a resolved promise would be a silent failure in the UI.

import { beforeEach, describe, expect, it, vi } from 'vitest'
import { RpcFailure, SlicerClient } from '../src/lib/slicer'

type Reply = Record<string, unknown>

function stubFetch(reply: Reply, status = 200) {
  const calls: { url: string; init: RequestInit }[] = []
  const fetchMock = vi.fn(async (url: string, init: RequestInit) => {
    calls.push({ url, init })
    return new Response(JSON.stringify(reply), {
      status,
      headers: { 'Content-Type': 'application/json' },
    })
  })
  vi.stubGlobal('fetch', fetchMock)
  return calls
}

beforeEach(() => {
  sessionStorage.clear()
  window.history.replaceState(null, '', '/')
  vi.unstubAllGlobals()
})

describe('SlicerClient.call', () => {
  it('sends a JSON-RPC 2.0 envelope with an incrementing id', async () => {
    const calls = stubFetch({ jsonrpc: '2.0', id: '1', result: { ok: true } })
    const client = new SlicerClient()
    await client.call('document.state')
    await client.call('plate.bed', { plate: 1 })

    const first = JSON.parse(String(calls[0].init.body))
    expect(first).toEqual({ jsonrpc: '2.0', id: '1', method: 'document.state', params: {} })
    const second = JSON.parse(String(calls[1].init.body))
    expect(second.id).toBe('2')
    expect(second.params).toEqual({ plate: 1 })
    expect(calls[0].url).toBe('/rpc')
  })

  it('returns the result payload', async () => {
    stubFetch({ jsonrpc: '2.0', id: '1', result: { plates: 2 } })
    await expect(new SlicerClient().call('document.state')).resolves.toEqual({ plates: 2 })
  })

  it('turns a JSON-RPC error into a rejection that keeps the code', async () => {
    stubFetch({ jsonrpc: '2.0', id: '1', error: { code: -32002, message: 'no such object' } })
    const client = new SlicerClient()
    await expect(client.call('object.remove', { id: 7 })).rejects.toBeInstanceOf(RpcFailure)
    await client.call('object.remove', { id: 7 }).catch((e: RpcFailure) => {
      expect(e.code).toBe(-32002)
      expect(e.message).toBe('no such object')
    })
  })

  it('reports the HTTP status when the service rejects the request outright', async () => {
    stubFetch({ error: 'forbidden' }, 403)
    await expect(new SlicerClient().call('document.state')).rejects.toThrow(/HTTP 403/)
  })

  it('names the method that failed', async () => {
    stubFetch({}, 500)
    await expect(new SlicerClient().call('slice.start')).rejects.toThrow(/slice\.start/)
  })
})

describe('token handling', () => {
  it('picks the token out of the query string, remembers it and cleans the address bar', async () => {
    window.history.replaceState(null, '', '/?token=abc123')
    const calls = stubFetch({ jsonrpc: '2.0', id: '1', result: {} })
    const client = new SlicerClient()

    expect(sessionStorage.getItem('slic3rw.token')).toBe('abc123')
    expect(window.location.search).toBe('')

    await client.call('document.state')
    expect(calls[0].url).toBe('/rpc?token=abc123')
    expect((calls[0].init.headers as Record<string, string>).Authorization).toBe('Bearer abc123')
  })

  it('reuses a remembered token when the address bar no longer has one', async () => {
    sessionStorage.setItem('slic3rw.token', 'kept')
    const calls = stubFetch({ jsonrpc: '2.0', id: '1', result: {} })
    await new SlicerClient().call('document.state')
    expect(calls[0].url).toContain('token=kept')
  })

  it('sends no credentials when there is no token to send', async () => {
    const calls = stubFetch({ jsonrpc: '2.0', id: '1', result: {} })
    await new SlicerClient().call('document.state')
    expect(calls[0].url).toBe('/rpc')
    expect((calls[0].init.headers as Record<string, string>).Authorization).toBeUndefined()
  })

  it('appends the token with & when the path already has a query', async () => {
    window.history.replaceState(null, '', '/?token=t1')
    const client = new SlicerClient()
    const url = (client as unknown as { url: (path: string) => string }).url('/events?x=1')
    expect(url).toBe('/events?x=1&token=t1')
  })
})

describe('SlicerClient.events', () => {
  it('subscribes to each named event and closes the stream on request', () => {
    const added: string[] = []
    const closed = vi.fn()
    class FakeEventSource {
      onopen: (() => void) | null = null
      onerror: (() => void) | null = null
      constructor(public url: string) {}
      addEventListener(name: string) {
        added.push(name)
      }
      close() {
        closed()
      }
    }
    vi.stubGlobal('EventSource', FakeEventSource)

    const seen: { event: string; data: unknown }[] = []
    const close = new SlicerClient().events((event, data) => seen.push({ event, data }))
    expect(added).toEqual(
      expect.arrayContaining(['slice_progress', 'job_done', 'arrange.done']),
    )
    close()
    expect(closed).toHaveBeenCalled()
  })
})
