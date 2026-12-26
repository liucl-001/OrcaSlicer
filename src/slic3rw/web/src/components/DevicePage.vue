// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The Device tab (MainFrame.cpp:465, the third page): which machines this install knows, and which
// filament sits in each slot of the one in use.
//
// This is the page that was missing: the machine list and the slots used to be pushed into the right
// rail's Materials and Printer pages, where they piled up with the settings tree. A printer is not a
// setting being edited for this plate — it is what the program is pointed at — so it gets its own
// screen, and the Prepare tab keeps the parameter tree to itself (D-026).
import FilamentPage from './FilamentPage.vue'
import PrinterPage from './PrinterPage.vue'
import type { useWorkbench } from '../composables/workbench'
import { useI18n } from '../composables/i18n'

defineProps<{ wb: ReturnType<typeof useWorkbench> }>()

const { t } = useI18n()
</script>

<template>
  <div class="device">
    <section class="column printers">
      <h3>{{ t('kv.printer') }}</h3>
      <PrinterPage
        :printers="wb.printers.value"
        :selected="wb.printer.value"
        :busy="wb.busy.value"
        @choose="wb.choosePrinter"
      />
    </section>

    <section class="column materials">
      <h3>{{ t('kv.filament') }}</h3>
      <FilamentPage
        :slots="wb.slots.value"
        :extruders="wb.extruders.value"
        :nozzles="wb.nozzles.value"
        :presets="wb.presets.value?.filament ?? []"
        :busy="wb.busy.value"
        @set-slot="wb.setSlot"
      />
    </section>
  </div>
</template>

<style scoped>
.device {
  display: flex;
  flex: 1;
  min-height: 0;
  gap: 1px;
  background: #2c2f36;
}

.column {
  display: flex;
  flex-direction: column;
  gap: 8px;
  min-height: 0;
  overflow-y: auto;
  padding: 12px 14px;
  background: #1b1d22;
}

.printers {
  flex: 0 0 420px;
}

.materials {
  flex: 1;
  min-width: 0;
}

h3 {
  margin: 0;
  font-size: 11px;
  font-weight: 600;
  letter-spacing: 0.04em;
  color: #8b95a3;
  text-transform: uppercase;
}
</style>
