// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

import { createApp } from 'vue'
import App from './App.vue'
import './style.css'
import { connect } from './bridge'

// The shell renders immediately and shows a connecting state; a page that waits for the host before
// painting its frame would look like a hung app on a cold start.
createApp(App)
  .provide('connect', connect)
  .mount('#app')
