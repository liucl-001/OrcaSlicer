// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// The workbench's own strings. Everything the studio says lives in these two tables, keyed by what
// the thing is rather than by where it sits, so a second layout can reuse a message without
// duplicating it.
//
// The other 21 languages do not get a hand-written table: web/tools/gen-locales.mjs seeds them from
// localization/i18n/<lang>/OrcaSlicer_<lang>.po, the catalogs the wx GUI is translated from, matching
// each English message against the msgids that already exist there. A message upstream has no wording
// for stays English — the shell's own sentences are nobody else's to translate yet.
//
// The settings rows are the second half of the story: their labels, tooltips and category names arrive
// from the service in English, as msgids of those same catalogs, so `translateText` looks them up in the
// per-language dictionary instead of round-tripping to a service that has no language of its own.

import { GENERATED_LOCALES, LABEL_LOADERS, LOCALE_LOADERS } from '../locales/catalog'

export type Locale = string

export const LOCALES: { id: Locale; label: string }[] = [
  { id: 'zh-CN', label: '中文' },
  { id: 'en-US', label: 'English' },
  ...GENERATED_LOCALES,
]

export type MessageTable = Record<string, string>

const ZH: MessageTable = {
  // frame
  'app.stage.prepare': '准备',
  'app.stage.preview': '预览',
  'app.stage.device': '设备',
  'menu.file': '文件',
  'status.log': '日志',
  'section.project': '工程',
  'app.connected': '服务已连接',
  'app.disconnected': '服务未连接',
  'app.error': '错误：{message}',
  'app.language': '语言',
  'common.remove': '移除',
  'common.cancel': '取消',

  // top bar
  'topbar.slice': '切片',
  'topbar.slicing': '切片中…',
  'topbar.undo': '撤销（待服务端接口 history.undo）',
  'topbar.redo': '重做（待服务端接口 history.redo）',

  // canvas toolbar
  'tool.move': '移动',
  'tool.rotate': '旋转',
  'tool.scale': '缩放',
  'tool.add': '添加模型',
  'tool.addplate': '加盘',
  'tool.orient': '自动摆正',
  'tool.arrange': '自动排列',
  'tool.more': '增加实例',
  'tool.fewer': '减少实例',
  'tool.splitobjects': '拆成对象',
  'tool.splitvolumes': '拆成部件',
  'tool.layerheight': '可变层高',
  'tool.needs': '{title}（待服务端接口 {method}）',

  // canvas view bar
  'view.iso': '默认视图',
  'view.front': '前视图',
  'view.back': '后视图',
  'view.left': '左视图',
  'view.right': '右视图',
  'view.top': '俯视图',
  'view.bottom': '仰视图',
  'view.grid': '网格线',
  'gizmo.move': '移动',
  'gizmo.rotate': '旋转',
  'gizmo.scale': '缩放',
  'menu.duplicate': '复制对象',
  'menu.center': '移到盘中心',
  'menu.drop': '落到热床',
  'menu.remove': '删除对象',
  'menu.split': '拆成对象',
  'menu.layerheight': '可变层高',
  'menu.add': '添加模型',
  'menu.arrange': '自动排列',
  'menu.addplate': '加盘',

  // plate strip
  'plate.index': '盘 {plate}',
  'plate.add': '新增空盘',
  'plate.duplicate': '复制盘',
  'plate.remove': '删除盘',
  'plate.name': '盘名',
  'plate.rename': '改名',
  'plate.last': '最后一张盘不能删',

  // parameter pages
  'page.global': '全局',
  'page.objects': '对象',
  'page.layer': '层',
  'page.filament': '材料',
  'page.printer': '打印机',
  'objects.empty': '还没有对象',
  'objects.meta': '{volumes} 体 / {instances} 实例',
  'objects.filament': '槽 {slot}',
  'section.transform': '变换',
  'section.transform.hint': '（原版为画布 gizmo，这里先用数值）',
  'action.move': '移动',
  'action.rotate': '旋转 °',
  'action.scale': '缩放 ×',
  'action.duplicate': '复制一份',
  'section.plates': '盘',
  'section.missing': '缺的接口',
  'missing.mesh': '摆放面 / 切割 / 简化 / 中空：需对应 object.*',
  'missing.paint': '支撑、接缝、多色绘制：需 object.set_face_paint',
  'kv.printer': '打印机',
  'kv.process': '工艺',
  'kv.filament': '材料',
  'section.settings.filament': '材料设置',
  'section.settings.printer': '打印机设置',
  'layer.empty': '层页放逐层参数：层高范围、逐层速度/流量覆盖，靠可变层高（工具条「层高」）与 layer.edit。',

  // settings tree
  'settings.kind.process': '工艺',
  'settings.kind.filament': '材料',
  'settings.kind.printer': '打印机',
  'settings.search': '搜索选项（名称 / 键 / 说明）',
  'settings.dirty': '{count} 项未保存',
  'settings.save': '保存预设',
  'settings.discard': '撤销改动',
  'settings.count': '{count} 项',
  'settings.empty': '正在读取选项定义…',
  'settings.noMatch': '没有匹配的选项',
  'settings.unsupported': '（{type}）暂未提供编辑器',
  'settings.other': '其它',

  // filaments
  'filament.summary': '{slots} 个耗材槽 / {extruders} 挤出机 / {nozzles} 喷嘴',
  'filament.system': '（系统预设 {count} 个）',
  'filament.empty': '还没有读到耗材槽（filament.slots 未返回）',
  'filament.unknown': '未知材料',
  'filament.temps': '喷 {nozzle}°C · 床 {bed}°C',
  'filament.cost': '{cost} 元/kg',

  // printers
  'printer.search': '搜索机型 / 预设名',
  'printer.current': '当前：{name}',
  'printer.empty': '还没有读到打印机（printer.list 未返回）',
  'printer.user': '用户',
  'printer.system': '系统',
  'printer.nomodel': '未标机型',
  'printer.size': '{width}×{depth}×{height} mm',
  'printer.nozzles': '喷嘴 {nozzles}',

  // preview bar
  'preview.toolpath': '工具路径',
  'preview.layer': '层',
  'preview.seam': '接缝',
  'preview.overhang': '悬垂',
  'preview.supports': '支撑',
  'preview.off': '关闭',
  'preview.travel': '空驶',
  'preview.layers': '第 {current} / {total} 层',
  'preview.z': 'Z {z} mm',
  'preview.slicing': '切片中',
  'preview.nogcode': '尚无 G-code',
  'preview.slice': '先切片',
  'stats.time': '预计时间',
  'stats.filament': '耗材',
  'stats.volume': '体积',
  'stats.travel': '空驶',
  'legend.extrusion': '挤出',
  'legend.support': '支撑',
  'legend.travel': '空驶',
  'legend.toggle': '{label}：点击隐藏/显示',
  'thumb.title': 'G-code 内嵌预览图',
  'thumb.alt': 'G-code 预览图 {width}×{height}',

  // paths and log
  'path.model': '模型路径（STL / 3MF / OBJ）',
  'path.project': '工程路径（.3mf）',
  'path.output': 'G-code 输出目录',
  'path.hint': '浏览器打不开本地文件对话框，先填路径',
  'action.import': '导入',
  'action.new': '新建',
  'action.open': '打开',
  'action.save': '保存',
  // the notification centre: toasts and dialogs
  'notice.close': '关闭',
  'notice.failed': '操作失败',
  'notice.shadowRemote': '参数已被别处修改，已同步到 rev {rev}',
  'notice.shadowSaved': '已保存 {count} 个预设',
  'notice.shadowDiscarded': '已撤销未保存的参数改动',
  'notice.shadowStale': '参数版本已变，正在同步',
  'notice.sliceDone': '切片完成：{path}',
  'notice.arranged': '排列完成',
  'notice.oriented': '摆正完成',
  'notice.sliceFailed': '切片失败',
  'log.empty': '尚无日志',
  'log.connected': '已连接切片服务',
  'log.imported': '已导入 {path}（现有 {objects} 个对象）',
  'log.new': '新建工程',
  'log.opened': '已打开 {path}',
  'log.saved': '工程已保存 {path}（{size} KB）',
  'log.objectRemoved': '已移除对象',
  'log.objectDuplicated': '已复制为 #{ids}',
  'log.moved': '已移动 ({x}, {y}, {z})',
  'log.centered': '已移到盘中心',
  'log.dropped': '已落到热床',
  'log.rotated': '已旋转 {degrees}°',
  'log.scaled': '已缩放 ×{factor}',
  'log.arranging': '正在排列…',
  'log.instances': '实例数 {count}',
  'log.arranged': '排列完成',
  'log.orienting': '正在摆正…',
  'log.splitObjects': '已拆成多个对象',
  'log.splitParts': '已拆成多个部件',
  'log.layerRange': '已设置层高 {from}–{to} mm 为 {height} mm',
  'log.layerCleared': '已清除可变层高',
  'layerheight.title': '可变层高',
  'layerheight.hint': '对选中对象的某个高度区间单独指定层高，和画布上拖动层高条写入的是同一份数据。',
  'layerheight.from': '起始高度 mm',
  'layerheight.to': '结束高度 mm',
  'layerheight.height': '层高 mm',
  'layerheight.apply': '应用',
  'layerheight.clear': '全部清除',
  'layerheight.none': '该对象还没有可变层高区间',
  'log.plateAdded': '已新增盘',
  'log.plateDuplicated': '已复制为盘 {plate}（共 {plates} 盘）',
  'log.plateRemoved': '已删除盘 {plate}（剩 {plates} 盘）',
  'log.plateRenamed': '盘 {plate} 改名为「{name}」',
  'log.presetsApplied': '已切换预设',
  'log.slotSet': '槽 {slot} 换成 {name}',
  'log.objectFilament': '对象 #{id} 改用槽 {slot}',
  'log.settingsLoaded': '已载入{kind}设置（{count} 项）',
  'log.optionSet': '{key} = {value}',
  'log.shadowSaved': '已写入 {count} 个预设',
  'log.shadowDiscarded': '已撤销未保存的设置改动',
  'log.shadowRemote': '设置已被别处修改，已同步到 rev {rev}',
  'log.shadowStale': '设置版本已变，先同步再切片',
  'log.sliceStarted': '开始切片 {job}',
  'log.sliceDone': '切片完成：{path}',
  'log.sliceFailed': '切片失败：{reason}',
  'log.sliceCancelRequested': '已请求取消',
  'log.layerPreview': '层预览：{count} 层',
  'log.toolpath': '工具路径：{layers} 层 / {roles} 种角色',
  'log.seam': '接缝：{count} 点',
  'log.overhang': '悬垂面：{count} 个（角度 {angle}°）',
  'log.supports': '支撑：{enforcers} 个强制区 / {blockers} 个阻挡区',
  'log.noThumbnail': 'G-code 里没有预览图：{reason}',
  'log.eventsClosed': '事件流断开，正在重连…',
  'err.unknown': '未知原因',
  'err.modelPath': '先填模型文件路径（STL / 3MF / OBJ）',
  'err.projectPath': '先填工程文件路径（.3mf）',
  'err.outputDir': '先填 G-code 输出目录',
  'phase.layer': '{phase} 第 {layer} 层',

  // extrusion roles, matching the service's role names
  'role.external_perimeter': '外墙',
  'role.perimeter': '内墙',
  'role.overhang_perimeter': '悬垂墙',
  'role.solid_infill': '实心填充',
  'role.top_solid_infill': '顶面',
  'role.bottom_surface': '底面',
  'role.internal_infill': '内部填充',
  'role.bridge_infill': '桥接',
  'role.internal_bridge_infill': '内部桥接',
  'role.gap_fill': '间隙填充',
  'role.ironing': '熨烫',
  'role.skirt': '裙边',
  'role.brim': '边缘',
  'role.support_material': '支撑',
  'role.support_material_interface': '支撑接触面',
  'role.support_transition': '支撑过渡',
  'role.wipe_tower': '擦料塔',
  'role.custom': '自定义',
  'role.mixed': '混合',
}

const EN: MessageTable = {
  'app.stage.prepare': 'Prepare',
  'app.stage.preview': 'Preview',
  'app.stage.device': 'Device',
  'menu.file': 'File',
  'status.log': 'Log',
  'section.project': 'Project',
  'app.connected': 'Service connected',
  'app.disconnected': 'Service not connected',
  'app.error': 'Error: {message}',
  'app.language': 'Language',
  'common.remove': 'Remove',
  'common.cancel': 'Cancel',

  'topbar.slice': 'Slice',
  'topbar.slicing': 'Slicing',
  'topbar.undo': 'Undo (waiting for history.undo)',
  'topbar.redo': 'Redo (waiting for history.redo)',

  'tool.move': 'Move',
  'tool.rotate': 'Rotate',
  'tool.scale': 'Scale',
  'tool.add': 'Add a model',
  'tool.addplate': 'Add a plate',
  'tool.orient': 'Auto orient',
  'tool.arrange': 'Arrange',
  'tool.more': 'Add instance',
  'tool.fewer': 'Remove instance',
  'tool.splitobjects': 'Split to objects',
  'tool.splitvolumes': 'Split to parts',
  'tool.layerheight': 'Variable layer height',
  'tool.needs': '{title} (waiting for {method})',

  // canvas view bar
  'view.iso': 'Default View',
  'view.front': 'Front View',
  'view.back': 'Rear View',
  'view.left': 'Left View',
  'view.right': 'Right View',
  'view.top': 'Top View',
  'view.bottom': 'Bottom View',
  'view.grid': 'Gridlines',
  'gizmo.move': 'Move',
  'gizmo.rotate': 'Rotate',
  'gizmo.scale': 'Scale',
  'menu.duplicate': 'Duplicate object',
  'menu.center': 'Centre on plate',
  'menu.drop': 'Drop to bed',
  'menu.remove': 'Delete object',
  'menu.split': 'Split to objects',
  'menu.layerheight': 'Variable layer height',
  'menu.add': 'Add model',
  'menu.arrange': 'Arrange',
  'menu.addplate': 'Add plate',

  'plate.index': 'Plate {plate}',
  'plate.add': 'Add an empty plate',
  'plate.duplicate': 'Duplicate',
  'plate.remove': 'Delete',
  'plate.name': 'Plate name',
  'plate.rename': 'Rename',
  'plate.last': 'The last plate cannot be deleted',

  'page.global': 'Global',
  'page.objects': 'Objects',
  'page.layer': 'Layers',
  'page.filament': 'Filament',
  'page.printer': 'Printer',
  'objects.empty': 'No objects yet',
  'objects.meta': '{volumes} vol / {instances} inst',
  'objects.filament': 'Slot {slot}',
  'section.transform': 'Transform',
  'section.transform.hint': '(a canvas gizmo in the original; numbers here)',
  'action.move': 'Move',
  'action.rotate': 'Rotate',
  'action.scale': 'Scale',
  'action.duplicate': 'Duplicate',
  'section.plates': 'Plates',
  'section.missing': 'Missing interfaces',
  'missing.mesh': 'Place on face / cut / simplify / hollow: needs the matching object.*',
  'missing.paint': 'Support, seam and multi-colour painting: needs object.set_face_paint',
  'kv.printer': 'Printer',
  'kv.process': 'Process',
  'kv.filament': 'Filament',
  'section.settings.filament': 'Filament settings',
  'section.settings.printer': 'Printer settings',
  'layer.empty':
    'The layer page carries per-layer settings: height range and per-layer speed or flow overrides, through variable layer height and layer.edit.',

  'settings.kind.process': 'Process',
  'settings.kind.filament': 'Filament',
  'settings.kind.printer': 'Printer',
  'settings.search': 'Search settings (name / key / help)',
  'settings.dirty': '{count} unsaved',
  'settings.save': 'Save preset',
  'settings.discard': 'Discard',
  'settings.count': '{count} settings',
  'settings.empty': 'Loading the option definitions…',
  'settings.noMatch': 'No matching setting',
  'settings.unsupported': '({type}) no editor yet',
  'settings.other': 'Other',

  'filament.summary': '{slots} slots / {extruders} extruders / {nozzles} nozzles',
  'filament.system': '({count} system presets)',
  'filament.empty': 'No filament slots loaded (filament.slots has not answered)',
  'filament.unknown': 'Unknown material',
  'filament.temps': 'Nozzle {nozzle}°C · Bed {bed}°C',
  'filament.cost': '{cost} per kg',

  'printer.search': 'Search model or preset',
  'printer.current': 'Current: {name}',
  'printer.empty': 'No printers loaded (printer.list has not answered)',
  'printer.user': 'User',
  'printer.system': 'System',
  'printer.nomodel': 'No model',
  'printer.size': '{width}×{depth}×{height} mm',
  'printer.nozzles': 'Nozzles {nozzles}',

  'preview.toolpath': 'Toolpaths',
  'preview.layer': 'Layers',
  'preview.seam': 'Seam',
  'preview.overhang': 'Overhang',
  'preview.supports': 'Support',
  'preview.off': 'Off',
  'preview.travel': 'Travel',
  'preview.layers': 'Layer {current} / {total}',
  'preview.z': 'Z {z} mm',
  'preview.slicing': 'Slicing',
  'preview.nogcode': 'No G-code yet',
  'preview.slice': 'Slice first',
  'stats.time': 'Estimated time',
  'stats.filament': 'Filament',
  'stats.volume': 'Volume',
  'stats.travel': 'Travel',
  'legend.extrusion': 'Extrusion',
  'legend.support': 'Support',
  'legend.travel': 'Travel',
  'legend.toggle': '{label}: click to hide or show',
  'thumb.title': 'The preview image embedded in the G-code',
  'thumb.alt': 'G-code preview {width}×{height}',

  'path.model': 'Model path (STL / 3MF / OBJ)',
  'path.project': 'Project path (.3mf)',
  'path.output': 'G-code output directory',
  'path.hint': 'The browser cannot open a native file dialog; type the path',
  'action.import': 'Import',
  'action.new': 'New',
  'action.open': 'Open',
  'action.save': 'Save',
  // the notification centre: toasts and dialogs
  'notice.close': 'Close',
  'notice.failed': 'That did not work',
  'notice.shadowRemote': 'Settings changed elsewhere, synced to rev {rev}',
  'notice.shadowSaved': 'Saved {count} presets',
  'notice.shadowDiscarded': 'Unsaved settings discarded',
  'notice.shadowStale': 'Settings moved on, syncing',
  'notice.sliceDone': 'Slicing finished: {path}',
  'notice.arranged': 'Arrangement finished',
  'notice.oriented': 'Orientation finished',
  'notice.sliceFailed': 'Slicing failed',
  'log.empty': 'No log yet',
  'log.connected': 'Connected to the slicing service',
  'log.imported': 'Imported {path} ({objects} objects now)',
  'log.new': 'New project',
  'log.opened': 'Opened {path}',
  'log.saved': 'Project saved to {path} ({size} KB)',
  'log.objectRemoved': 'Object removed',
  'log.objectDuplicated': 'Duplicated as #{ids}',
  'log.moved': 'Moved ({x}, {y}, {z})',
  'log.centered': 'Centred on the plate',
  'log.dropped': 'Dropped to the bed',
  'log.rotated': 'Rotated {degrees}°',
  'log.scaled': 'Scaled ×{factor}',
  'log.arranging': 'Arranging…',
  'log.instances': 'Instances: {count}',
  'log.arranged': 'Arrangement finished',
  'log.orienting': 'Orienting…',
  'log.splitObjects': 'Split into objects',
  'log.splitParts': 'Split into parts',
  'log.layerRange': 'Layer height {from}–{to} mm set to {height} mm',
  'log.layerCleared': 'Variable layer height cleared',
  'layerheight.title': 'Variable layer height',
  'layerheight.hint': 'Sets one layer height over a Z range of the selected object — the same data the layer-height bar writes on the canvas.',
  'layerheight.from': 'From Z (mm)',
  'layerheight.to': 'To Z (mm)',
  'layerheight.height': 'Layer height (mm)',
  'layerheight.apply': 'Apply',
  'layerheight.clear': 'Clear all',
  'layerheight.none': 'This object has no variable layer height ranges',
  'log.plateAdded': 'Plate added',
  'log.plateDuplicated': 'Copied to plate {plate} ({plates} plates)',
  'log.plateRemoved': 'Deleted plate {plate} ({plates} left)',
  'log.plateRenamed': 'Plate {plate} renamed to {name}',
  'log.presetsApplied': 'Presets applied',
  'log.slotSet': 'Slot {slot} set to {name}',
  'log.objectFilament': 'Object #{id} prints from slot {slot}',
  'log.settingsLoaded': 'Loaded {kind} settings ({count})',
  'log.optionSet': '{key} = {value}',
  'log.shadowSaved': 'Saved {count} preset(s)',
  'log.shadowDiscarded': 'Unsaved settings discarded',
  'log.shadowRemote': 'Settings changed elsewhere, synced to rev {rev}',
  'log.shadowStale': 'Settings moved on; syncing before slicing',
  'log.sliceStarted': 'Slicing started, {job}',
  'log.sliceDone': 'Slicing finished: {path}',
  'log.sliceFailed': 'Slicing failed: {reason}',
  'log.sliceCancelRequested': 'Cancellation requested',
  'log.layerPreview': 'Layer preview: {count} layers',
  'log.toolpath': 'Toolpaths: {layers} layers, {roles} roles',
  'log.seam': 'Seam: {count} points',
  'log.overhang': 'Overhang: {count} faces (angle {angle}°)',
  'log.supports': 'Support: {enforcers} enforcer areas / {blockers} blocker areas',
  'log.noThumbnail': 'The G-code carries no preview image: {reason}',
  'log.eventsClosed': 'Event stream closed, reconnecting…',
  'err.unknown': 'unknown reason',
  'err.modelPath': 'Type a model path first (STL / 3MF / OBJ)',
  'err.projectPath': 'Type a project path first (.3mf)',
  'err.outputDir': 'Type a G-code output directory first',
  'phase.layer': '{phase}, layer {layer}',

  'role.external_perimeter': 'Outer wall',
  'role.perimeter': 'Inner wall',
  'role.overhang_perimeter': 'Overhang wall',
  'role.solid_infill': 'Solid infill',
  'role.top_solid_infill': 'Top surface',
  'role.bottom_surface': 'Bottom surface',
  'role.internal_infill': 'Internal infill',
  'role.bridge_infill': 'Bridge',
  'role.internal_bridge_infill': 'Internal bridge',
  'role.gap_fill': 'Gap fill',
  'role.ironing': 'Ironing',
  'role.skirt': 'Skirt',
  'role.brim': 'Brim',
  'role.support_material': 'Support',
  'role.support_material_interface': 'Support interface',
  'role.support_transition': 'Support transition',
  'role.wipe_tower': 'Wipe tower',
  'role.custom': 'Custom',
  'role.mixed': 'Mixed',
}

const TABLES: Record<Locale, MessageTable> = { 'zh-CN': ZH, 'en-US': EN }

/** Messages loaded so far. Every locale the shell can show has at most one entry here once its chunk
 *  has been fetched; `translate` reads this map, so a component re-renders when a language arrives. */
const loaded: Record<string, MessageTable> = { 'zh-CN': ZH, 'en-US': EN }

/** English text the service sends -> translation, per loaded locale. Separate from the message tables
 *  because these are somebody else's msgids: an option label, a tooltip, a category name. */
const dictionaries: Record<string, Record<string, string>> = {}

export type CatalogState = { loaded: Record<string, MessageTable>; dictionaries: Record<string, Record<string, string>> }

/** The live caches, for the composable to wrap in a ref so a late-arriving chunk re-renders. */
export function catalogState(): CatalogState {
  return { loaded, dictionaries }
}

/** The languages this studio offers, authored two first. */
export function locales(): Locale[] {
  return LOCALES.map((item) => item.id)
}

/** Fetches a language's frame messages. The settings dictionary is a separate, much larger file and is
 *  only fetched by `loadDictionary`, when a page that shows service text actually opens. */
export async function loadLocale(locale: Locale): Promise<void> {
  if (loaded[locale]) return
  const loader = LOCALE_LOADERS[locale]
  if (!loader) return
  const messages = await loader()
  loaded[locale] = messages.default
}

/** Loads only the settings dictionary, for pages that need translated option text. */
export async function loadDictionary(locale: Locale): Promise<void> {
  if (dictionaries[locale]) return
  const loader = LABEL_LOADERS[locale]
  if (!loader) return
  const labels = await loader()
  dictionaries[locale] = labels.default
}

/** Every locale's table, for tests and for the language switch to prove they agree. A locale whose
 *  chunk has not been fetched reports an empty table rather than throwing. */
export function messages(locale: Locale): MessageTable {
  return loaded[locale] ?? {}
}

/** The table a message is authored in. */
export function authoredMessages(locale: Locale): MessageTable {
  return TABLES[locale] ?? {}
}

export function dictionary(locale: Locale): Record<string, string> {
  return dictionaries[locale] ?? {}
}

/** Keys are the contract between the two authored tables: a key present in one and missing in the other
 *  is a half-translated UI, and this is how a test catches it. */
export function messageKeys(): string[] {
  return Object.keys(ZH).sort()
}

/** The first language among the browser's preferences that this build can show, else the fallback.
 *  Region matters only where the catalogs differ: Traditional Chinese and Brazilian Portuguese have
 *  their own chunks, every other Chinese tag is Simplified, every other Portuguese tag is Brazilian. */
export function detectLocale(preferred: readonly string[], fallback: Locale = 'en-US'): Locale {
  const known = new Set(locales())
  for (const tag of preferred) {
    const lower = tag.toLowerCase()
    const region = lower.replace('_', '-')
    if (region.startsWith('zh')) {
      return /-(tw|hk|mo|hant)\b/.test(region) ? 'zh-TW' : 'zh-CN'
    }
    if (region.startsWith('pt')) return 'pt-BR'
    if (known.has(region)) return region
    const base = region.split('-')[0]
    if (known.has(base)) return base
    if (base === 'en') return 'en-US'
  }
  return fallback
}

/** Substitutes {name} placeholders. A placeholder without a value keeps its braces, so a missing
 *  value is visible in the UI instead of silently vanishing. */
export function formatMessage(template: string, params: Record<string, string | number> = {}): string {
  return template.replace(/\{(\w+)\}/g, (whole, name: string) =>
    name in params ? String(params[name]) : whole,
  )
}

/** Looks the key up in the requested locale, then in English, then in Chinese, then reports the key
 *  itself — a missing message is a visible key, never an empty label. Translations may reference other
 *  keys via `@key`, which keeps shared words (Cancel, Remove) written once. */
export function translate(
  locale: Locale,
  key: string,
  params: Record<string, string | number> = {},
): string {
  const resolved = resolve(locale, key, 0)
  return formatMessage(resolved, params)
}

function resolve(locale: Locale, key: string, depth: number): string {
  const raw = loaded[locale]?.[key] ?? EN[key] ?? ZH[key]
  if (raw === undefined) return key
  if (depth < 4 && raw.startsWith('@')) return resolve(locale, raw.slice(1), depth + 1)
  return raw
}

/** Translates text the *service* sent — an option label, a tooltip, a category name. Those arrive as
 *  English msgids of the upstream catalogs, so the dictionary answers them. A value that still carries
 *  positional markers (`%1%`, `%s`) is dropped: the service's text has no such arguments, so the entry
 *  is a different sentence and substituting it would produce a broken one. A lone `%` is fine — some
 *  tooltips talk about percentages. Text the dictionary does not know comes back unchanged. */
export function translateText(locale: Locale, text: string): string {
  if (!text) return text
  if (locale === 'en-US') return text
  const hit = dictionaries[locale]?.[text]
  if (hit === undefined || hit === '' || /%\d*\$?[a-z]|%\d+%/i.test(hit)) return text
  return hit
}





