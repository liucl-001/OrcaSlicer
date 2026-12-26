// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// A stand-in host for `npm run dev` in a plain browser: enough to render the shell and a plugin
// panel with no OrcaSlicer running. It answers the same frames the real host does, and its answers
// are deliberately boring so a page that only works against the mock is obvious.
import type { Json } from './bridge'
import { receive } from './bridge'

type Frame = { v: number; kind: string; id?: number; method?: string; params?: Json; topic?: string; payload?: Json }

const capabilities = [
  { name: 'command.ui.tab.create', face: 'command', implemented: 'app', thread: 'ui' },
  { name: 'command.ui.control.set_value', face: 'command', implemented: 'app', thread: 'ui' },
  { name: 'data.ui.tab.count', face: 'data', implemented: 'app', thread: 'ui' },
  { name: 'data.document.current_plate_index', face: 'data', implemented: 'app', thread: 'ui' },
]

// A plugin tab as the host would describe it: title plus controls, built from the same shape the
// native tab builder already consumes.
const tab = {
  tab: 1,
  title: 'Demo chaos_a',
  controls: [
    { id: 'status', type: 'label', text: 'waiting' },
    { id: 'run', type: 'button', text: 'Run' },
    { id: 'note', type: 'text', text: '' },
    { id: 'auto', type: 'check', text: 'Auto', checked: true },
  ],
}

export function installMockHost() {
  let clicks = 0

  const answer = (frame: Frame): void => {
    if (frame.kind === 'req') {
      let data: Json = null
      let ok = true
      let code = -32601
      let message = `mock has no ${frame.method}`
      switch (frame.method) {
        case 'ui.ready':
          ok = true
          data = { v: 1, theme: 'dark', locale: 'zh_CN', capabilities }
          break
        case 'plugin.tab.describe':
          ok = true
          data = tab as unknown as Json
          break
        case 'command.ui.control.set_value':
          // Echo it back as the host would, so the page sees the round trip.
          ok = true
          data = null
          queueMicrotask(() =>
            receive(
              JSON.stringify({
                v: 1,
                kind: 'event',
                topic: 'ui.control.set_value',
                source: 'chaos_a',
                payload: frame.params,
              }),
            ),
          )
          break
        case 'command.ui.notify':
          ok = true
          data = null
          break
        default:
          break
      }
      receive(JSON.stringify({ v: 1, kind: 'res', id: frame.id, ok, data, code, message }))
      return
    }
    if (frame.kind === 'event') {
      // Stand-in for a plugin: a click on its button comes back as the plugin changing the label,
      // which is the same round trip the native demo plugin performs.
      if (frame.topic === 'ui.control') {
        const p = (frame.payload ?? {}) as { event?: string; id?: string }
        if (p.event === 'click') {
          clicks += 1
          receive(
            JSON.stringify({
              v: 1,
              kind: 'event',
              topic: 'ui.control.set_value',
              source: 'chaos_a',
              payload: { id: 'status', value: `clicked ${clicks}` },
            }),
          )
        }
      }
      return
    }
  }

  return {
    send(text: string) {
      let frame: Frame
      try {
        frame = JSON.parse(text) as Frame
      } catch {
        return
      }
      answer(frame)
    },
    blob() {
      return null
    },
  }
}
