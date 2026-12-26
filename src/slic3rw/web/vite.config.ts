// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

import { defineConfig } from 'vite'
import vue from '@vitejs/plugin-vue'

// Assets are served by the host over the app:// scheme, so every URL must be relative.
// The build target is whatever the three engines actually support: WebView2 (Chromium),
// WKWebView (Safari 17+) and WebKitGTK 2.44+ all clear this bar.
export default defineConfig({
  base: './',
  plugins: [vue()],
  build: {
    outDir: 'dist',
    target: 'es2022',
    assetsInlineLimit: 0,
    rollupOptions: {
      output: {
        // One chunk per entry keeps the host's resource mapping trivial.
        manualChunks: undefined,
      },
    },
  },
  server: {
    port: 5173,
    strictPort: true,
    // Development talks to a service the developer started by hand: no token juggling beyond the
    // ?token= the page already remembers, no CORS, because both live on loopback under one origin.
    proxy: {
      '/rpc': { target: 'http://127.0.0.1:62821', changeOrigin: false },
      '/events': { target: 'http://127.0.0.1:62821', changeOrigin: false, ws: false },
      '/health': { target: 'http://127.0.0.1:62821', changeOrigin: false },
    },
  },
})
