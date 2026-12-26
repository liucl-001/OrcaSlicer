// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// The layout split (D-026, D-027): the file verbs live behind "File" in the top bar, the plates sit
// under the canvas, the G-code view keeps its own control column, and the Device tab is a screen of
// its own rather than two pages pushed into the parameter rail.
import { describe, expect, it, vi } from 'vitest'
import { ref } from 'vue'
import { mount } from '@vue/test-utils'
import DevicePage from '../src/components/DevicePage.vue'
import FileMenu from '../src/components/FileMenu.vue'
import PlateBar from '../src/components/PlateBar.vue'
import PreviewBar from '../src/components/PreviewBar.vue'
import StatusBar from '../src/components/StatusBar.vue'

/** A workbench stand-in with only the refs the menu, the strips and the device page read. */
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

describe('the File menu', () => {
  it('stays closed until asked, so the workbench carries no standing column of path fields', async () => {
    const wb = stub()
    const wrapper = mount(FileMenu, { props: { wb } as never, attachTo: document.body })

    expect(wrapper.find('[data-field="model-path"]').exists()).toBe(false)
    await wrapper.find('[data-action="file-menu"]').trigger('click')
    expect(wrapper.find('[data-field="model-path"]').exists()).toBe(true)

    for (const field of ['model-path', 'project-path', 'output-dir']) {
      expect(wrapper.find(`[data-field="${field}"]`).exists()).toBe(true)
    }
    for (const action of ['import', 'new', 'open', 'save']) {
      expect(wrapper.find(`[data-action="${action}"]`).exists()).toBe(true)
    }
    wrapper.unmount()
  })

  it('writes the typed path through the workbench and closes once a verb has run', async () => {
    const wb = stub()
    const wrapper = mount(FileMenu, { props: { wb } as never, attachTo: document.body })
    await wrapper.find('[data-action="file-menu"]').trigger('click')

    await wrapper.find('[data-field="model-path"]').setValue('D:/models/cube.stl')
    expect(wb.modelPath.value).toBe('D:/models/cube.stl')

    await wrapper.find('[data-action="import"]').trigger('click')
    expect(wb.loadModel).toHaveBeenCalledOnce()
    expect(wrapper.find('[data-field="model-path"]').exists()).toBe(false)
    wrapper.unmount()
  })

  it('disables the verbs while the service is working, so a second press cannot race the first', async () => {
    const wb = stub()
    wb.busy.value = true
    const wrapper = mount(FileMenu, { props: { wb } as never, attachTo: document.body })
    await wrapper.find('[data-action="file-menu"]').trigger('click')

    for (const action of ['import', 'new', 'open', 'save']) {
      expect(wrapper.find(`[data-action="${action}"]`).attributes('disabled')).toBeDefined()
    }
    wrapper.unmount()
  })

  it('closes on a click outside, the way a menu does', async () => {
    const wb = stub()
    const wrapper = mount(FileMenu, { props: { wb } as never, attachTo: document.body })
    await wrapper.find('[data-action="file-menu"]').trigger('click')
    expect(wrapper.find('[data-field="model-path"]').exists()).toBe(true)

    // jsdom has no PointerEvent; the handler only reads `target`, so a bubbling Event is enough.
    document.body.dispatchEvent(new Event('pointerdown', { bubbles: true }))
    await wrapper.vm.$nextTick()
    expect(wrapper.find('[data-field="model-path"]').exists()).toBe(false)
    wrapper.unmount()
  })
})

describe('the plate strip', () => {
  it('is a row under the canvas and a column in a rail, from one component', () => {
    const wb = stub()
    const row = mount(PlateBar, { props: { plates: wb.plates.value, busy: false, name: '' } })
    expect(row.classes()).not.toContain('column')

    const column = mount(PlateBar, {
      props: { plates: wb.plates.value, busy: false, name: '', column: true },
    })
    expect(column.classes()).toContain('column')
  })
})

describe('the G-code view column', () => {
  const props = {
    kind: 'toolpath' as const,
    preview: null,
    toolpath: {
      layers: [{ z: 0.2, paths: [] }],
      layer_count: 1,
      roles: [{ id: 1, name: 'ExternalPerimeter', colour: '#ff0000' }],
      paths: [],
    },
    roleVisible: {},
    thumbnail: { found: true, width: 300, height: 300, base64: 'AAAA', mime: 'image/png' },
    layerLimit: 1,
    currentZ: 0.2,
    showTravel: false,
    busy: false,
    percent: 100,
    phase: '',
    idle: true,
    gcodePath: 'D:/out/cube.gcode',
  }

  it('stacks the slider, modes, legend and thumbnail down the left of the toolpath', () => {
    const wrapper = mount(PreviewBar, { props: { ...props, column: true } as never })
    expect(wrapper.classes()).toContain('column')
    expect(wrapper.find('[data-control="layer-slider"]').exists()).toBe(true)
    expect(wrapper.find('[data-control="gcode-thumbnail"]').exists()).toBe(true)
    expect(wrapper.findAll('[data-preview]')).toHaveLength(5)
  })

  it('still works as the strip along the bottom when it is not asked for a column', () => {
    const wrapper = mount(PreviewBar, { props: props as never })
    expect(wrapper.classes()).not.toContain('column')
  })

  // An empty G-code view is where the wx tab would also have nothing to draw, so it says what is
  // missing and carries the button that fixes it rather than leaving a blank plate.
  it('offers the slice when there is no G-code yet', async () => {
    const wrapper = mount(PreviewBar, { props: { ...props, gcodePath: '' } as never })
    expect(wrapper.find('[data-control="preview-empty"]').exists()).toBe(true)
    await wrapper.find('[data-action="slice-here"]').trigger('click')
    expect(wrapper.emitted('slice')).toHaveLength(1)
  })

  it('prints the numbers the wx statistics box prints, in hours and metres', () => {
    const wrapper = mount(PreviewBar, {
      props: {
        ...props,
        statistics: {
          time_seconds: 5400,
          filament_length_mm: 12345,
          filament_volume_mm3: 29800,
          travel_mm: 4200,
          per_extruder: [],
        },
      } as never,
    })
    const stats = wrapper.find('[data-control="preview-stats"]')
    expect(stats.exists()).toBe(true)
    expect(stats.text()).toContain('1h 30m')
    expect(stats.text()).toContain('12.35 m')
    expect(stats.text()).toContain('29.8 cm³')
    expect(stats.text()).toContain('4.20 m')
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
      props: { ...base, last: { time: '17:54:39', text: 'Connected to the slicing service' }, open: true },
    })
    expect(wrapper.find('.last').text()).toContain('Connected to the slicing service')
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
