// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

<script setup lang="ts">
// The canvas toolbar of the wx app, in its own order and with its own separators
// (src/slic3r/GUI/GLCanvas3D.cpp:_init_main_toolbar). A tool that the service cannot do yet is
// shown disabled and its tooltip names the RPC it waits for — that is better than hiding it, because
// hiding it makes the gap invisible and the gap is what this port has to close.

interface Tool {
  name: string
  title: string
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

const tools: Tool[] = [
  { name: 'add', title: '添加模型', run: props.onLoad },
  { name: 'addplate', title: '加盘', run: props.onAddPlate },
  { name: 'orient', title: '自动摆正', needs: 'object.orient' },
  { name: 'arrange', title: '自动排列', run: props.onArrange },
  { name: 'more', title: '增加实例', needs: 'object.add_instance', divider: true },
  { name: 'fewer', title: '减少实例', needs: 'object.remove_instance' },
  { name: 'splitobjects', title: '拆成对象', needs: 'object.split' },
  { name: 'splitvolumes', title: '拆成部件', needs: 'object.split' },
  { name: 'layerheight', title: '可变层高', needs: 'layer.edit' },
]

// The wx toolbar is icon-only; the web one has no icon set to borrow, so each tool is a short
// label. The name stays the wx internal name so it can be matched to the original by eye.
const labels: Record<string, string> = {
  add: '＋',
  addplate: '盘＋',
  orient: '摆正',
  arrange: '排列',
  more: '实例＋',
  fewer: '实例－',
  splitobjects: '拆对象',
  splitvolumes: '拆部件',
  layerheight: '层高',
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
        :title="tool.needs ? `${tool.title}（待服务端接口 ${tool.needs}）` : tool.title"
        :data-tool="tool.name"
        @click="tool.run?.()"
      >
        {{ labels[tool.name] }}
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
