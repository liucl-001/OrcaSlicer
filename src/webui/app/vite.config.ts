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
  },
})
