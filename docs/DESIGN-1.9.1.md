# MarkNote 1.9.1 设计与交互说明

版本：1.9.1.0  
范围：顶栏视图条从“当前模式 + 渲染/源码”两个复合按钮改为四个显式按钮；分栏滚动双向跟随；只读视图编辑保护；`--root` 启动清空旧工作区。

## 1. 为什么改

1.9 的顶栏只有两个语义重叠的按钮：

- `编辑模式`：点击后循环 编辑 → 分栏 → 纯文本 → 渲染；
- `源码` / `渲染`：又对当前视图做一次切换。

结果是用户无法从按钮文字知道“现在在哪个视图”，也无法一步到达“分栏”或“纯文本”；在渲染视图点格式按钮还会改到隐藏的源码。本轮把“选择视图”和“编辑格式”彻底分开。

## 2. 四个按钮

顶栏右侧固定顺序：

| 按钮 | bridge id | 行为 | 格式工具 |
| --- | --- | --- | --- |
| 编辑 | `btn.view_edit` | 只显示原生 Markdown 编辑器 | 可用 |
| 分栏 | `btn.view_split` | 左编辑器 + 右 WebView2 预览 | 可用 |
| 纯文本 | `btn.view_preview` | 只显示原生只读预览 | 隐藏/禁用 |
| 渲染 | `btn.view_render` | 整页 WebView2 渲染 | 隐藏/禁用 |

- 当前视图用蓝底白字（`RGB(9,105,218)`），非当前视图浅灰底深色字，自绘 `WM_DRAWITEM`。
- 四个按钮是独立 `BS_OWNERDRAW` 按钮，不是 radio、不是分段控件；点击当前按钮是幂等的。
- 宽度 `54 / 54 / 64 / 54`，间距 4px；后接 8px 间隔和“自动保存”。1280 逻辑宽下不重叠；窗口最小宽度 1040 时仍完整可见。
- 旧 `btn.mode`（循环四视图）和 `btn.render`（源码/渲染切换）保留为隐藏的 1×1 兼容控件，仅用于旧 probe 和旧快捷键脚本；正常界面不可见。
- 键盘 `F9` 仍循环四视图；菜单仍可切换；旧 `btn.mode` / `btn.render` 的 bridge 行为不变。

## 3. 只读视图保护

`g_viewMode`：`0 编辑`、`1 分栏`、`2 纯文本`、`3 渲染`。

```c
editable = (g_viewMode == 0 || g_viewMode == 1);
```

`layout()` 在非编辑视图对以下控件 `ShowWindow(SW_HIDE)` + `EnableWindow(FALSE)`：

- `H1`、`H2`、粗体、斜体、列表、代码 六个格式按钮；
- “图片 ▾”菜单。

切回编辑/分栏时恢复显示与启用。bridge 的 `click` 动作会检查 `IsWindowEnabled`，所以在渲染视图点 `btn.fmt_h1` 返回 HTTP 409 `control disabled`，不会修改隐藏源码，也不会触发自动保存。

## 4. 分栏滚动跟随

### 4.1 编辑器 → 预览

1. RichEdit 收到 `EN_VSCROLL`（滚轮、拖动滚动条、键盘翻页等）。
2. `editor_scroll_ratio()` 计算：
   \[
   ratio = \frac{firstVisibleLine}{lineCount - visibleLines}
   \]
   并夹在 `0..1`。
3. `sync_editor_to_preview()` 设置 160ms 防回声窗口，调用 `wv_scroll_to()`。
4. WebView2 执行 `window.__mnScrollTo(ratio)`，按 `(scrollHeight - innerHeight) * ratio` 设置 `scrollTop`。

### 4.2 预览 → 编辑器

1. `preview.html` 监听 `scroll`，节流 50ms，向宿主 `postMessage({type:'scroll', ratio})`。
2. `webview.cpp` 的 `MsgHandler` 解析 JSON number，投递 `WV_WM_SCROLL`，`lParam = ratio * 10000`。
3. `WM_APP` 分支调用 `sync_preview_to_editor(ratio)`：反算目标首行，`EM_LINESCROLL` 滚动 RichEdit。
4. 滚动编辑器前设置同样的 160ms 防回声窗口，避免“预览 → 编辑器 → 预览”循环。

### 4.3 重新渲染后的位置恢复

- 分栏时 `render_rendered()` 把当前 `editor_scroll_ratio()` 一起传给 WebView2。
- `preview.html` 在 `render(md, base, scroll)` 后 80ms、320ms 各恢复一次，兼顾 Mermaid 异步排版导致的高度变化。
- 全渲染模式固定从顶部开始，不继承分栏位置。

### 4.4 已知精度边界

当前按“源码行比例”映射，不是按标题锚点。长段落、大图片、Mermaid 图形的高度与源码行数不成比例时，两侧可能相差一两段；方向正确、不会失控。后续可升级为“最近标题锚点 + 行内偏移”的两级映射。

## 5. 启动工作区修正

`--root=<目录>` 启动时，如果用户没有显式 `--file`：

- 保存的当前笔记仍在任一新 root 下：保留并恢复，避免同一目录重开时丢掉上次位置；
- 当前笔记不属于任何新 root：清空 `g_curNote`、`g_curNote2`、`g_dirty`，编辑区为空；
- 目录树始终显示新 root，不再出现“树是新目录、正文是上一个库文件”的串工作区。

`--root=<单个 .md>` 仍按“启动即打开该文件”处理。

## 6. 兼容与测试

新增 `tools/probe_view19.py`，11 项：

- 四按钮可见且不重叠；
- 四个按钮各自到达对应视图；
- 渲染视图格式按钮隐藏/禁用，点击 409 且正文不变；
- 纯文本视图格式按钮隐藏；
- 编辑/分栏恢复格式工具；
- 重复点击当前视图幂等；
- 启动工作区不串旧目录。

原有 83 项回归（核心 43、布局 10、双栏 18、标题 12）继续保留；旧 probe 依赖的 `btn.mode` / `btn.render` 仍作为隐藏兼容控件存在。

## 7. 明确不做

- 不把四个按钮做成可拖动的分段滑块；按钮直达比滑块少一次点击。
- 不在纯文本/渲染视图保留格式按钮；阅读态不应能改文件。
- 不做预览区独立悬浮工具条；当前顶栏一条足够，避免第二套操作入口。
- 双栏（两个文档）暂不做滚动联动；联动只针对同一文档的分栏预览。
