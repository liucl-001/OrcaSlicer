// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// Draws whatever the notification centre holds: the toast stack in the corner of the canvas and the one
// dialog that is waiting for an answer. Nothing else in the shell talks to the user about an outcome —
// pages call lib/notifications.ts and this component makes it visible, so wording, placement and
// dismissal behave the same everywhere.
import { computed } from 'vue'
import { dialogs, runDialogAction, toasts, dismissToast } from '../lib/notifications'
import { useI18n } from '../composables/i18n'

const { t } = useI18n()

const top = computed(() => dialogs.value[0] ?? null)
</script>

<template>
  <div class="notices">
    <div class="toasts">
      <div
        v-for="item in toasts"
        :key="item.id"
        class="toast"
        :class="item.level"
        :data-level="item.level"
        role="status"
      >
        <div class="body">
          <strong v-if="item.title">{{ item.title }}</strong>
          <span>{{ item.message }}</span>
        </div>
        <button class="x" :title="t('notice.close')" @click="dismissToast(item.id)">✕</button>
      </div>
    </div>

    <div v-if="top" class="veil">
      <div class="dialog" :class="top.level" role="dialog" aria-modal="true">
        <h3 v-if="top.title">{{ top.title }}</h3>
        <p>{{ top.message }}</p>
        <div class="actions">
          <button
            v-for="(action, index) in top.actions"
            :key="action.label"
            class="btn"
            :class="action.kind ?? 'default'"
            @click="runDialogAction(top.id, index)"
          >
            {{ action.label }}
          </button>
        </div>
      </div>
    </div>
  </div>
</template>

<style scoped>
.notices {
  pointer-events: none;
}

.toasts {
  position: fixed;
  right: 16px;
  bottom: 120px;
  z-index: 40;
  display: flex;
  flex-direction: column;
  gap: 6px;
  width: 320px;
}

.toast {
  display: flex;
  gap: 8px;
  align-items: flex-start;
  padding: 8px 10px;
  font-size: 12px;
  color: #dfe4ea;
  background: #23262d;
  border: 1px solid #363b45;
  border-left-width: 3px;
  border-radius: 6px;
  box-shadow: 0 6px 18px rgba(0, 0, 0, 0.35);
  pointer-events: auto;
}

.toast.info {
  border-left-color: #4a90d9;
}

.toast.success {
  border-left-color: #3fa66a;
}

.toast.warning {
  border-left-color: #d8a13a;
}

.toast.error {
  border-left-color: #cf5a5a;
}

.toast .body {
  display: flex;
  flex: 1;
  flex-direction: column;
  gap: 2px;
  min-width: 0;
}

.toast .body strong {
  font-weight: 600;
}

.toast .body span {
  overflow-wrap: anywhere;
}

.toast .x {
  color: #8b95a3;
  background: transparent;
  border: none;
  cursor: pointer;
}

.veil {
  position: fixed;
  inset: 0;
  z-index: 50;
  display: flex;
  align-items: center;
  justify-content: center;
  background: rgba(0, 0, 0, 0.45);
  pointer-events: auto;
}

.dialog {
  width: min(420px, 86vw);
  padding: 16px 18px;
  color: #dfe4ea;
  background: #212429;
  border: 1px solid #363b45;
  border-top: 3px solid #4a90d9;
  border-radius: 8px;
  box-shadow: 0 12px 32px rgba(0, 0, 0, 0.5);
}

.dialog.warning {
  border-top-color: #d8a13a;
}

.dialog.error {
  border-top-color: #cf5a5a;
}

.dialog h3 {
  margin: 0 0 8px;
  font-size: 14px;
}

.dialog p {
  margin: 0 0 14px;
  font-size: 12px;
  line-height: 1.5;
  overflow-wrap: anywhere;
}

.actions {
  display: flex;
  justify-content: flex-end;
  gap: 8px;
}

.btn {
  padding: 5px 12px;
  font-size: 12px;
  color: #dfe4ea;
  background: #2b2f37;
  border: 1px solid #3a404b;
  border-radius: 5px;
  cursor: pointer;
}

.btn.primary {
  color: #0e1116;
  background: #7fb2e5;
  border-color: #7fb2e5;
}

.btn.danger {
  color: #ffe3e3;
  background: #7a3030;
  border-color: #9c4040;
}
</style>
