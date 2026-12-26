// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// The layout split (D-026): what the left rail shows, what the status line says, and that the Device
// tab is a screen of its own rather than two pages pushed into the parameter rail.
import { describe, expect, it, vi } from 'vitest'
import { ref } from 'vue'
import { mount } from '@vue/test-utils'
import DevicePage from '../src/components/DevicePage.vue'
import LeftSidebar from '../src/components/LeftSidebar.vue'
import PlateBar from '../src/components/PlateBar.vue'
import StatusBar from '../src/components/StatusBar.vue'

/** A workbench stand-in with only the refs the rail and the device page read. */
function stub() {
  return {
    busy: ref(false),
    modelPath: ref(''),
    projectPath: ref(''),
    outDir: ref(''),
    printer: ref('Creality Ender-3 V3 SE'),
    process: ref('0.20mm Standard'),
    filament: ref('Generic PLA'),
    plateName: ref(''),
    plates: ref([
      { plate: 1, current: true, objects: 2 },
      { plate: 2, current: false, objects: 0 },
    ]),
    loadModel: vi.fn(),
    newProject: vi.fn(),
    openProject: vi.fn(),
    saveProject: vi.fn(),
    addPlate: vi.fn(),
    selectPlate: vi.fn(),
    duplicatePlate: vi.fn(),
    removePlate: vi.fn(),
    renamePlate: vi.fn(),
    printers: ref([
      { name: 'Creality Ender-3 V3 SE', model: 'Ender-3 V3 SE', source: 'system', selected: true, bed: [220, 220], printable_height: 250, nozzles: [0.4] },
      { name: 'Bambu A1', model: 'A1', source: 'user', selected: false, bed: [256, 256], printable_height: 256, nozzles: [0.4] },
    ]),
    slots: ref([
      { index: 1, name: 'Generic PLA', type: 'PLA', colour: '#ff8800' },
      { index: 2, name: 'Generic PETG', type: 'PETG', colour: '#2288ff' },
    ]),
    extruders: ref(1),
    nozzles: ref(1),
    presets: ref({ printer: [], process: [], filament: ['Generic PLA', 'Generic PETG'] }),
    choosePrinter: vi.fn(),
    setSlot: vi.fn(),
  }
}

describe('the left rail', () => {
  it('holds the file verbs the wx File menu had, each on its own path field', async () => {
    const wb = stub()
    const wrapper = mount(LeftSidebar, { props: { wb } as never })

    for (const field of ['model-path', 'project-path', 'output-dir']) {
      expect(wrapper.find(`[data-field="${field}"]`).exists()).toBe(true)
    }
    for (const action of ['import', 'new', 'open', 'save']) {
      expect(wrapper.find(`[data-action="${action}"]`).exists()).toBe(true)
    }

    await wrapper.find('[data-field="model-path"]').setValue('D:/models/cube.stl')
    expect(wb.modelPath.value).toBe('D:/models/cube.stl')

    await wrapper.find('[data-action="import"]').trigger('click')
    expect(wb.loadModel).toHaveBeenCalledOnce()
  })

  it('disables the verbs while the service is working, so a second press cannot race the first', async () => {
    const wb = stub()
    wb.busy.value = true
    const wrapper = mount(LeftSidebar, { props: { wb } as never })

    for (const action of ['import', 'new', 'open', 'save']) {
      expect(wrapper.find(`[data-action="${action}"]`).attributes('disabled')).toBeDefined()
    }
  })

  it('summarises the machine in use and hands the Device tab to the caller', async () => {
    const wb = stub()
    const wrapper = mount(LeftSidebar, { props: { wb } as never })

    expect(wrapper.text()).toContain('Creality Ender-3 V3 SE')
    expect(wrapper.text()).toContain('0.20mm Standard')

    await wrapper.find('[data-action="device"]').trigger('click')
    expect(wrapper.emitted('device')).toHaveLength(1)
  })

  it('carries the plate list, so the three bottom strips are down to one status line', () => {
    const wb = stub()
    const wrapper = mount(LeftSidebar, { props: { wb } as never })

    const strip = wrapper.findComponent(PlateBar)
    expect(strip.exists()).toBe(true)
    expect(strip.classes()).toContain('column')
    expect(wrapper.findAll('[data-plate]')).toHaveLength(2)
  })
})

describe('the plate strip', () => {
  it('stacks when it is asked for the rail and stays a row otherwise', () => {
    const wb = stub()
    const row = mount(PlateBar, { props: { plates: wb.plates.value, busy: false, name: '' } })
    expect(row.classes()).not.toContain('column')

    const column = mount(PlateBar, {
      props: { plates: wb.plates.value, busy: false, name: '', column: true },
    })
    expect(column.classes()).toContain('column')
  })
})

describe('the status line', () => {
  const base = { connected: true, busy: false, percent: 0, phase: '', last: null, open: false }

  it('is the only thing at the bottom: a dot and a word when idle', () => {
    const wrapper = mount(StatusBar, { props: base })
    expect(wrapper.find('.dot').classes()).toContain('on')
    expect(wrapper.find('.progress').exists()).toBe(false)
    expect(wrapper.text()).toContain('No log yet')
  })

  it('shows the progress of a running slice, clamped to 0–100', () => {
    const wrapper = mount(StatusBar, {
      props: { ...base, busy: true, percent: 145, phase: 'Generating G-code' },
    })
    expect(wrapper.find('.fill').attributes('style')).toContain('width: 100%')
    expect(wrapper.text()).toContain('145%')

    const negative = mount(StatusBar, { props: { ...base, busy: true, percent: -3, phase: '' } })
    expect(negative.find('.fill').attributes('style')).toContain('width: 0%')
  })

  it('repeats the last message and opens the log on request', async () => {
    const wrapper = mount(StatusBar, {
      props: { ...base, last: { time: '17:54:39', text: '已连接切片服务' }, open: true },
    })
    expect(wrapper.find('.last').text()).toContain('已连接切片服务')
    expect(wrapper.find('.last').text()).toContain('17:54:39')
    expect(wrapper.find('[data-action="log"]').classes()).toContain('active')

    await wrapper.find('[data-action="log"]').trigger('click')
    expect(wrapper.emitted('toggle-log')).toHaveLength(1)
  })

  it('says so when the service is gone', () => {
    const wrapper = mount(StatusBar, { props: { ...base, connected: false } })
    expect(wrapper.find('.dot').classes()).not.toContain('on')
    expect(wrapper.text()).toContain('Service not connected')
  })
})

describe('the Device tab', () => {
  it('lists the machines and the slots side by side, apart from the settings tree', async () => {
    const wb = stub()
    const wrapper = mount(DevicePage, { props: { wb } as never, global: { stubs: {} } })

    expect(wrapper.text()).toContain('Creality Ender-3 V3 SE')
    expect(wrapper.text()).toContain('Bambu A1')
    expect(wrapper.text()).toContain('Generic PETG')

    // Choosing a machine goes back through the workbench, which is the only write path (D-020).
    const buttons = wrapper.findAll('button')
    const a1 = buttons.find((button) => button.text().includes('Bambu A1'))
    expect(a1).toBeTruthy()
    await a1!.trigger('click')
    expect(wb.choosePrinter).toHaveBeenCalledWith('Bambu A1')
  })
})
