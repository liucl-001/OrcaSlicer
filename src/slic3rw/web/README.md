# webui

界面层从 wx 控件迁到 WebView 里的 Vue 应用。契约见 `docs/web-ui-bridge.md`。

```
app/          Vue 3 + Vite + three.js 前端
```

## 开发

```powershell
cd src/slic3rw/webui/app
npm install
npm run dev      # http://127.0.0.1:5173，没有宿主时自动用 ./src/mock.ts 顶上
npm run build    # vue-tsc 类型检查 + 产物到 dist/
```

装上宿主后，用 `XYZSLICER_WEBUI_DEV=http://127.0.0.1:5173` 让主程序直接加载 dev server，改一个
`.vue` 文件即改即见，不用重编 C++。

## 约定

- 页面只通过 `src/bridge.ts` 与宿主说话，三条通道（`req/res`、`event`、`blob`）之外没有后门。
- 方法名沿用宿主的 `command.*` / `data.*` 能力面，和插件用同一张清单。
- three.js 对象不进 Vue 响应式：用 `shallowRef` / `markRaw` 持有，渲染逻辑放 composable，组件只给容器。
- 不引 UI 组件库；颜色全走 CSS 变量，主题由宿主通过 `data-theme` 给。
