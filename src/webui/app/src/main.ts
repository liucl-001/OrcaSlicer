import { createApp } from 'vue'
import App from './App.vue'
import './style.css'
import { connect } from './bridge'

// The shell renders immediately and shows a connecting state; a page that waits for the host before
// painting its frame would look like a hung app on a cold start.
createApp(App)
  .provide('connect', connect)
  .mount('#app')
