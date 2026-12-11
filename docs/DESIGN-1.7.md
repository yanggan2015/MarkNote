# MarkNote 设计文档（1.7 线）

> 面向实现的完整设计：为什么是原生 Win32、数据怎么放、交互怎么定、哪些做了、哪些没做。
> 本文档与 `DESIGN.md`（按版本累积的决策记录）互补：那份记"每一版为什么这么改"，这份是"整体是什么"。

## 1. 产品定义

**一句话**：一个 OneNote 手感的 Windows 桌面 Markdown 笔记本——左边是笔记本/分区/页面，右边是纸张；但纸张落盘就是普通的 `.md` 文件，随时能用任何编辑器打开、能进 Git。

**目标用户**：长期用 Markdown 记东西、又嫌"文件管理器 + 编辑器"两套东西割裂的人。

**三条不可让步的约束**（用户原话的工程化）：

1. 操作方便第一：新建 ≤ 2 次点击；打开笔记 1 次点击；不弹模态框打断写作。
2. 实现方便第二：不引入运行时框架、不需要安装 Node/.NET；单 exe 绿色运行。
3. 调试方便第三：每个功能都能被脚本驱动、被断言，而不是只能靠人点。

**明确的非目标**：不做云同步、不做多人协作、不做富文本落盘、不做数据库。笔记的真相只有一个——磁盘上的 `.md`。

## 2. 技术选型

| 方案 | 结论 | 理由 |
| --- | --- | --- |
| WebView2 + 网页壳 | 只用于**渲染视图** | 渲染 Markdown（表格/图片/Mermaid）网页生态最成熟；但整壳用网页会带来启动慢、输入法/快捷键要自己补、文件操作要过桥 |
| 原生 Win32 + RichEdit | **主界面** | 冷启动 < 1 秒、单 exe、输入法与右键菜单是系统的、拖放/树控件免费 |
| Electron / Tauri | 否 | 体积、启动、内存都不符合"随手打开记一笔" |
| 自研 HTTP 桥接 | 是 | 让 AI/脚本像操作 DOM 一样操作窗口（`/ui-tree /state /action`），测试与自动化都靠它 |

最终形态：**原生 Win32 C 主程序 + 内嵌 WebView2 渲染面板**。渲染是"第二视图"，渲染器挂了也不影响写作。

## 3. 架构

```
MarkNote.exe
├── main.c        窗口、树、编辑器、命令、布局、设置（单文件，约 3.6k 行）
├── bridge.c      127.0.0.1 HTTP 桥：/capabilities /ui-tree /state /action /logs
├── md.c          纯文本预览用的轻量 Markdown 渲染（RichEdit 富文本）
├── webview.cpp   WebView2 宿主：加载 web/preview.html，marked + mermaid 渲染
└── web/          preview.html / marked.min.js / mermaid.min.js / WebView2Loader.dll
```

三条桥接铁律（来自 `win32-ai-ui-bridge`）：

1. 控件操作必须在 UI 线程（HTTP 线程只投递 `UI_BRIDGE_WM_ACTION`）。
2. 每个控件有稳定字符串 id（`btn.save`、`edit.markdown`、`tree.notes`）。
3. 必须有 `/state` 业务真值（不是"控件长什么样"，而是"文档是什么状态"）。

## 4. 数据模型

**没有数据库。** 三层：

1. **位置（place）**：工作区里的一个根，是一个目录，或一个单独的 `.md`。`g_roots[]`，最多 16 个。
2. **笔记（note）**：位置下的 `.md` 文件，路径一律存**绝对路径**（`g_curNote` 等），比较用大小写不敏感的 `path_eq`。
3. **配置**：`%APPDATA%\MarkNote\state.ini`，UTF-16LE 带 BOM，自写读写器（系统 INI API 会把中文路径写成 ANSI 乱码）。

配置分节：`[workspace]` 位置列表、`[hidden]` 从列表移除的项、`[recent]` 最近 12 篇、`[collapsed]`/`[expanded]` 文件夹开合状态、`[app]` 上次笔记/视图/窗口位置。

**磁盘约定**：删除进同目录 `.trash`（可撤销）；改名/移动用 `MoveFileEx`；保存先写临时文件再原子替换。

## 5. 交互模型（对齐 OneNote 的地方）

| OneNote 动作 | MarkNote 对应 |
| --- | --- |
| 新建页面 | `Ctrl+N`，落在当前选中的文件夹/位置 |
| 新建分区/分区组 | `Ctrl+Shift+N` 新建文件夹 |
| 点页面即看 | 单击树节点即载入，无"打开"按钮 |
| 页面列表 | 左侧 TreeView（位置 → 文件夹 → 笔记） |
| 搜索 | `Ctrl+F`，标题 + 正文，结果以"搜索结果：N 篇"成树 |
| 最近 | 树顶「最近打开」虚拟节 |
| 多页面并排 | `Ctrl+\` 双栏，同一窗口两篇 |
| 拖动整理 | 拖笔记到文件夹；拖位置上下排序 |

**视图四态**（F9 循环）：编辑 / 分栏（左源码右渲染）/ 纯文本（原生极速预览）/ 渲染（全屏 WebView2）。`Ctrl+E` 源码↔渲染。

**编辑区占空比**：默认目录 21% 宽、上限 320px；`Ctrl+B` 收目录、`F11` 只留正文。工具栏只有一行、高度 38px。

## 6. 关键设计决策

1. **渲染层隔离**：WebView2 只挂在 `preview.rendered` 这个宿主窗口上，初始化失败只影响"渲染"视图，编辑器照常。启动日志分阶段写 `%TEMP%\marknote-start.log`。
2. **绝对路径 + 最长前缀归属**：一个笔记属于哪个位置由 `root_owning()` 决定，这样"从列表移除"和"最近打开只显示本工作区"才有确定语义。
3. **删除三级语义**：位置（目录）只移出列表；位置（单文件）进 `.trash` 并移出；子项进所属位置 `.trash`。移动/改名要同步 `recent`、`hidden`、`collapsed/expanded` 里的路径（`state_repath`）。
4. **双栏不做"两个窗口"**：`--new-instance` 是逃生口；同窗口双栏解决"对照两篇"的主场景，且共享一套快捷键/菜单。
5. **保存路由看"最后一次编辑的窗格"**，不看 `GetFocus()`——点保存按钮时焦点在按钮上，`GetFocus()` 必然不是编辑器。
6. **折叠状态按文件夹记**：`[collapsed]` 与 `[expanded]` 两张表，建树时先看 collapsed、再看 expanded、最后用"默认展开一层"兜底。
7. **导出**：HTML 用 `preview.html` 当模板、内联 marked/mermaid（离线单文件）；PDF 用 `ICoreWebView2_7::PrintToPdf`，与渲染视图同源。
8. **关联 .md 只写 HKCU**，并诚实提示 Win10+ 的 UserChoice 可能覆盖；另给"打开默认应用设置"入口。

## 7. 测试策略

三层，全部通过 HTTP 桥驱动真实窗口，不 mock：

| 套件 | 覆盖 | 现状 |
| --- | --- | --- |
| `tools/probe.py` | 43 项：新建/改名/删除/撤销/搜索/多位置/插入/导出/单实例 | 1.7 build 上 43/43 |
| `tools/probe_multiroot.py` | 7 项：多目录 + 任意路径单文件同屏 | 1.6 基线通过，1.7 待复跑 |
| `tools/probe_v17.py` | 18 项：移动、双栏、折叠持久化（含杀进程重启） | 15/18，见 STATUS |

原则：断言业务真值（文件是否在磁盘、`/state` 字段），不断言"按钮变灰"这类表象。

## 8. 目录与构建

- `src/` 源码；`web/` 前端资源；`third_party/webview2/` SDK 头。
- `build.ps1`：windres → g++ 编 webview → gcc 链接 →（可选 `-Slim` / `-Dist`）。
- 工具链：MinGW-w64 gcc（`C:\msys64\mingw64`），无 MSVC 依赖。
- 产物：`MarkNote.exe`（含桥接）、`MarkNote-slim.exe`（无桥接，`nm` 中 `ui_bridge*` 为 0）。

## 9. 已知边界

- 纯文本预览不含表格/图片/图表（设计如此，它是 WebView2 缺席时的应急视图）。
- 同一文件不能在两个窗格同时编辑（双栏会拒绝把主栏当前篇再开一次）。
- TreeView 拖放的插入线依赖系统绘制，高 DPI 下位置需目测确认。
- 无安装包（绿色 zip）；`.md` 关联受系统默认应用策略限制。
