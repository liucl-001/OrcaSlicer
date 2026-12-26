// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

import { defineConfig } from 'vite'
import vue from '@vitejs/plugin-vue'

// The dev server proxies to the slicing service so the page is same-origin with /rpc and /events:
// no CORS, and the token travels as an ordinary header. Change the port with SLIC3RW_PORT.
const port = Number(process.env.SLIC3RW_PORT ?? 62821)

export default defineConfig({
  plugins: [vue()],
  server: {
    port: 5173,
    proxy: {
      '/rpc': `http://127.0.0.1:${port}`,
      '/events': `http://127.0.0.1:${port}`,
      '/health': `http://127.0.0.1:${port}`,
    },
  },
})
