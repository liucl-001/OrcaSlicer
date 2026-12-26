// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// Kept apart from vite.config.ts on purpose: vitest carries its own copy of Vite, and mixing the two
// sets of types in one file makes the config itself a type error. The tests here cover the plain
// TypeScript modules — the scene builders and the RPC client — so they need no Vue plugin at all.

import { defineConfig } from 'vitest/config'

export default defineConfig({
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
