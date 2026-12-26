// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// Kept apart from vite.config.ts on purpose: vitest carries its own copy of Vite, and mixing the two
// sets of types in one file makes the config itself a type error. The tests cover the plain TypeScript
// modules (the RPC client, the scene builders, the view table) and, since the page was split into tabs,
// the components that decide what each tab shows — so the Vue plugin is needed here too.

import { defineConfig } from 'vitest/config'
import vue from '@vitejs/plugin-vue'

export default defineConfig({
  // `as never`: the plugin is typed against the top-level Vite while this config is typed against
  // vitest's bundled copy. They are the same plugin at runtime; only the type identities differ, and
  // casting here is what keeps this file type-checkable as its own comment above warns.
  plugins: [vue() as never],
  test: {
    environment: 'jsdom',
    include: ['tests/**/*.test.ts'],
    coverage: {
      provider: 'v8',
      include: ['src/lib/**/*.ts'],
      // Not the default `coverage/`: a stale directory inside the tree gets locked by the virus
      // scanner between runs and the report then fails on mkdir. node_modules is already ignored.
      reportsDirectory: 'node_modules/.cache/coverage',
      thresholds: { lines: 80, functions: 80, statements: 80, branches: 75 },
    },
  },
})
