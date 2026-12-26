// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The canvas toolbar of the wx app, in its own order and with its own separators
// (src/slic3r/GUI/GLCanvas3D.cpp:_init_main_toolbar). A tool that the service cannot do yet is
// shown disabled and its tooltip names the RPC it waits for — that is better than hiding it, because
// hiding it makes the gap invisible and the gap is what this port has to close.

import { useI18n } from '../composables/i18n'

interface Tool {
  name: string
  /** Message key of the tooltip; the short label is `tool.short.<name>`. */
  key: string
  /** Method that has to exist before this button can do anything; empty when it already can. */
  needs?: string
  run?: () => void
  /** Draws a divider before this tool, matching the separator in the original toolbar. */
  divider?: boolean
}

const props = defineProps<{
  onArrange: () => void
  onAddPlate: () => void
  onLoad: () => void
}>()

const { t } = useI18n()

const tools: Tool[] = [
  { name: 'add', key: 'tool.add', run: props.onLoad },
  { name: 'addplate', key: 'tool.addplate', run: props.onAddPlate },
  { name: 'orient', key: 'tool.orient', needs: 'object.orient' },
  { name: 'arrange', key: 'tool.arrange', run: props.onArrange },
  { name: 'more', key: 'tool.more', needs: 'object.add_instance', divider: true },
  { name: 'fewer', key: 'tool.fewer', needs: 'object.remove_instance' },
  { name: 'splitobjects', key: 'tool.splitobjects', needs: 'object.split' },
  { name: 'splitvolumes', key: 'tool.splitvolumes', needs: 'object.split' },
  { name: 'layerheight', key: 'tool.layerheight', needs: 'layer.edit' },
]

// The wx toolbar is icon-only; the web one has no icon set to borrow, so each tool is a short
// label. The name stays the wx internal name so it can be matched to the original by eye.
function shortLabel(tool: Tool): string {
  return t(`tool.short.${tool.name}`)
}

function tip(tool: Tool): string {
  const title = t(tool.key)
  return tool.needs ? t('tool.needs', { title, method: tool.needs }) : title
}
</script>

<template>
  <div class="toolcolumn">
    <template v-for="tool in tools" :key="tool.name">
      <div v-if="tool.divider" class="tool-divider" />
      <button
        class="tool"
        :class="{ todo: !!tool.needs }"
        :disabled="!tool.run"
        :title="tip(tool)"
        :data-tool="tool.name"
        @click="tool.run?.()"
      >
        {{ shortLabel(tool) }}
      </button>
    </template>
  </div>
</template>

<style scoped>
.toolcolumn {
  position: absolute;
  left: 12px;
  top: 12px;
  display: flex;
  flex-direction: column;
  gap: 4px;
  padding: 4px;
  background: rgba(24, 26, 30, 0.92);
  border: 1px solid #2c2f36;
  border-radius: 8px;
  z-index: 2;
}

.tool {
  width: 46px;
  height: 32px;
  font-size: 11px;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 6px;
  cursor: pointer;
  white-space: nowrap;
}

.tool:hover:not(:disabled) {
  background: #2c313a;
}

.tool:disabled {
  color: #6b7280;
  background: #1b1d22;
  border-color: #2a2e36;
  cursor: not-allowed;
}

.tool-divider {
  height: 1px;
  margin: 2px 4px;
  background: #333844;
}
</style>
