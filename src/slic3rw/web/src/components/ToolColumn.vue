// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The canvas toolbar of the wx app, in its own order and with its own separators
// (src/slic3r/GUI/GLCanvas3D.cpp:_init_main_toolbar). A tool that the service cannot do yet is
// shown disabled and its tooltip names the RPC it waits for — that is better than hiding it, because
// hiding it makes the gap invisible and the gap is what this port has to close.
//
// Icon-only, like the original: eight two-character labels stacked in a column read as a wall of
// text and leave the canvas less room than the wx toolbar does. The paths are drawn here rather than
// borrowed from resources/images because those are painted for a light toolbar (fixed fills, no
// currentColor), so they cannot follow hover, disabled, or a dark theme. Each button keeps its name
// in `aria-label`, which is what a screen reader and the accessibility tree report.

import { useI18n } from '../composables/i18n'
import type { GizmoMode } from '../lib/gizmo'

interface Tool {
  name: string
  /** Message key of the tooltip. */
  key: string
  /** Method that has to exist before this button can do anything; empty when it already can. */
  needs?: string
  /** Set when the tool acts on the selected object and has nothing to act on otherwise. */
  needsSelection?: boolean
  run?: () => void
  /** Draws a divider before this tool, matching the separator in the original toolbar. */
  divider?: boolean
}

const props = defineProps<{
  onArrange: () => void
  onAddPlate: () => void
  onLoad: () => void
  onOrient: () => void
  onMore: () => void
  onFewer: () => void
  onSplitObjects: () => void
  onSplitVolumes: () => void
  onLayerHeight: () => void
  /** The last three act on the selected object; the wx toolbar greys them out with nothing picked. */
  hasSelection: boolean
  /** The manipulation handle set currently on the canvas; the matching button reads as pressed. */
  gizmo: GizmoMode
  onGizmo: (mode: GizmoMode) => void
}>()

const { t } = useI18n()

/** Pressing the active mode again puts the handles away, the way the wx toggle buttons behave. */
function toggle(mode: Exclude<GizmoMode, null>) {
  props.onGizmo(props.gizmo === mode ? null : mode)
}

const tools: Tool[] = [
  { name: 'move', key: 'tool.move', run: () => toggle('move') },
  { name: 'rotate', key: 'tool.rotate', run: () => toggle('rotate') },
  { name: 'scale', key: 'tool.scale', run: () => toggle('scale') },
  { name: 'add', key: 'tool.add', run: props.onLoad, divider: true },
  { name: 'addplate', key: 'tool.addplate', run: props.onAddPlate },
  { name: 'orient', key: 'tool.orient', run: props.onOrient },
  { name: 'arrange', key: 'tool.arrange', run: props.onArrange },
  { name: 'more', key: 'tool.more', run: props.onMore, needsSelection: true, divider: true },
  { name: 'fewer', key: 'tool.fewer', run: props.onFewer, needsSelection: true },
  { name: 'splitobjects', key: 'tool.splitobjects', run: props.onSplitObjects, needsSelection: true },
  { name: 'splitvolumes', key: 'tool.splitvolumes', run: props.onSplitVolumes, needsSelection: true },
  { name: 'layerheight', key: 'tool.layerheight', run: props.onLayerHeight, needsSelection: true },
]

/** One entry per tool: stroke paths on a 16×16 grid, so every icon shares the same weight and
 *  optical size. */
const icons: Record<string, string[]> = {
  move: ['M8 1.6v12.8', 'M1.6 8h12.8', 'M6.4 3.2L8 1.6l1.6 1.6', 'M6.4 12.8L8 14.4l1.6-1.6', 'M3.2 6.4L1.6 8l1.6 1.6', 'M12.8 6.4L14.4 8l-1.6 1.6'],
  rotate: ['M13 8a5 5 0 1 1-1.7-3.8', 'M13.2 1.8v3.4h-3.4'],
  scale: ['M2 14V6', 'M2 14h8', 'M2 14l5.4-5.4', 'M9.4 2h4.6v4.6'],
  add: ['M2.5 1.5h11a1 1 0 0 1 1 1v11a1 1 0 0 1-1 1h-11a1 1 0 0 1-1-1v-11a1 1 0 0 1 1-1z', 'M8 5v6', 'M5 8h6'],
  addplate: ['M1.5 10.4l6.5 3 6.5-3', 'M1.5 6.2l6.5-3 6.5 3-6.5 3z', 'M12.6 1.2v3.2', 'M11 2.8h3.2'],
  orient: ['M8 1.6l5.2 2.9v6L8 13.6l-5.2-2.9v-6z', 'M8 7.6v6', 'M8 7.6l5.2-2.9', 'M8 7.6L2.8 4.7'],
  arrange: ['M2 2h5.2v5.2H2zM8.8 2H14v5.2H8.8zM2 8.8h5.2V14H2zM8.8 8.8H14V14H8.8z'],
  more: ['M2.4 8.4h5.2v5.2H2.4z', 'M11.4 1.6v4.4', 'M9.2 3.8h4.4'],
  fewer: ['M2.4 8.4h5.2v5.2H2.4z', 'M9.2 3.8h4.4'],
  splitobjects: ['M1.8 2.2h4.8v4.8H1.8zM9.4 9h4.8v4.8H9.4z'],
  splitvolumes: ['M2 2.4h12v11.2H2z'],
  layerheight: ['M1.6 4h6M1.6 8h6M1.6 12h6', 'M11.2 4.2v7.6', 'M9.8 5.5L11.2 4.1l1.4 1.4', 'M9.8 10.5l1.4 1.4 1.4-1.4'],
}

/** The cut edges: a dashed line instead of a solid one. Kept separate from `d` so the two kinds do
 *  not need their own element in the template. */
const cuts: Record<string, string> = {
  splitobjects: 'M8.2 1.4v13.2',
  splitvolumes: 'M8 2.4v11.2',
}

function tip(tool: Tool): string {
  const title = t(tool.key)
  return tool.needs ? t('tool.needs', { title, method: tool.needs }) : title
}

/** A tool that edits the selection is disabled while there is nothing selected, exactly the way the
 *  wx toolbar greys those buttons out. */
function disabled(tool: Tool): boolean {
  return !tool.run || (tool.needsSelection === true && !props.hasSelection)
}
</script>

<template>
  <div class="toolcolumn">
    <template v-for="tool in tools" :key="tool.name">
      <div v-if="tool.divider" class="tool-divider" />
      <button
        class="tool"
        :class="{ todo: !!tool.needs, active: gizmo === tool.name }"
        :disabled="disabled(tool)"
        :title="tip(tool)"
        :aria-label="t(tool.key)"
        :aria-pressed="gizmo === tool.name"
        :data-tool="tool.name"
        @click="tool.run?.()"
      >
        <svg viewBox="0 0 16 16" aria-hidden="true">
          <path v-for="(d, index) in icons[tool.name]" :key="index" :d="d" />
          <path v-if="cuts[tool.name]" class="cut" :d="cuts[tool.name]" />
        </svg>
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
  display: grid;
  place-items: center;
  width: 36px;
  height: 32px;
  padding: 0;
  color: var(--fg);
  background: #22252b;
  border: 1px solid #333844;
  border-radius: 6px;
  cursor: pointer;
}

.tool svg {
  width: 20px;
  height: 20px;
  fill: none;
  stroke: currentColor;
  stroke-width: 1.3;
  stroke-linecap: round;
  stroke-linejoin: round;
}

.tool .cut {
  stroke-dasharray: 1.5 1.5;
}

.tool:hover:not(:disabled) {
  background: #2c313a;
  border-color: #4a5160;
}

.tool:disabled {
  color: #6f7787;
  background: #1b1d22;
  border-color: #2a2e36;
  cursor: not-allowed;
}

/* A pressed manipulation mode, so the canvas state has a visible owner in the toolbar. */
.tool.active {
  color: #0f1114;
  background: #4ca3e0;
  border-color: #63b6f0;
}

.tool-divider {
  height: 1px;
  margin: 2px 4px;
  background: #333844;
}
</style>

