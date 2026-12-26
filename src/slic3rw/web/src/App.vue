// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
import { onMounted, provide, ref } from 'vue'
import { connect, ready } from './bridge'
import type { ReadyInfo } from './bridge'
import PluginPanelPage from './pages/PluginPanelPage.vue'

const info = ref<ReadyInfo | null>(null)
const failure = ref<string>('')

onMounted(async () => {
  try {
    info.value = await connect()
  } catch (e) {
    failure.value = (e as { message?: string }).message ?? String(e)
  }
})

provide('hostReady', ready)
</script>

<template>
  <div class="shell" :data-theme="info?.theme ?? 'dark'">
    <!-- The host owns the tab strip; this bar only proves the page is live and tells a developer
         which transport it ended up on. It goes away once the real shell lands. -->
    <header class="bar">
      <span class="brand">OrcaSlicer</span>
      <span v-if="info" class="pill">web ui · {{ info.locale }} · {{ info.capabilities.length }} caps</span>
      <span v-else-if="failure" class="pill error">{{ failure }}</span>
      <span v-else class="pill">connecting…</span>
    </header>

    <main class="page">
      <PluginPanelPage v-if="info" />
      <p v-else class="muted">等待宿主…</p>
    </main>
  </div>
</template>
