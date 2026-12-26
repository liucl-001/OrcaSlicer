// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

import { createApp } from 'vue'
import App from './App.vue'
import { currentLocale, ensure } from './composables/i18n'
import './style.css'

// The page paints its frame immediately and connects to the service from there; waiting for a
// connection before painting would look like a hung app on a cold start.
//
// The language chunk is the one thing worth waiting a moment for: painting a German shell with
// English frame text for one frame and then flipping it is worse than mounting 20ms later. A failed
// fetch mounts anyway — the English fallback is a page, not an error.
const locale = currentLocale()
const ready =
  locale === 'zh-CN' || locale === 'en-US' ? Promise.resolve() : ensure(locale)
void ready.then(() => createApp(App).mount('#app'))
