# MarkNote（墨记）设计文档

目标：Windows 桌面 Markdown 笔记本。像 OneNote 一样「新建即写、随手归类、随时查看」，但磁盘上一律是纯 `.md` 文件，可被 git / Obsidian / VSCode 直接复用。

优先级：**① 操作方便 ② 实现方便 ③ 调试方便**。以下所有设计决策都按这个顺序取舍。

---

## 1. 技术选型：原生 Win32（推荐）而不是 WebView2

| 维度 | 原生 Win32 C | WebView2 + 网页前端 |
| --- | --- | --- |
| 操作手感 | 冷启动 < 100ms，输入零延迟，无「网页加载中」 | 冷启动 0.5–1.5s（运行时初始化），输入有轻微延迟 |
| 安装/依赖 | 单 exe，约 300KB，无运行时 | 依赖 WebView2 Runtime（Win10 1803+ 一般自带，但企业/精简系统常缺） |
| 实现成本 | 编辑器是系统 EDIT，预览要自己写 Markdown 渲染（约 300 行） | 前端可用 marked.js / CodeMirror，但 C 侧调 WebView2 要走 COM/C++，胶水代码比前端多 |
| 调试成本 | 一个 gcc + printf 日志，UI 与逻辑同进程，可直接断点 | 双进程 + JS↔COM 桥，出问题要同时看两端日志 |
| 与 AI 桥接整合 | 同一进程，控件树直接枚举，`/state` 直接读内存 | 状态在 JS 里，要额外写 postMessage 通道 |
| 富文本预览能力 | 基础 Markdown（标题/粗斜体/代码/列表/引用/链接） | 完整（表格、图片、Mermaid、KaTeX） |

**结论：P0 用原生 Win32 C。** 理由：这个产品的核心卖点是「打开就能写、写了就存」，性能与零依赖比渲染花哨更重要；而「操作方便」来自快捷键和自动保存，不来自网页技术。WebView2 的额外收益（表格/图片/Mermaid）属于 P1，且架构上已经把渲染隔离在 `md.c` 里，将来换 WebView2 预览只换一个模块。

> 若后续确实需要「表格 + 图片 + 代码高亮」的完整预览，再做一个 WebView2 预览窗（C++/COM 单独一个 DLL），编辑区与数据层完全不动。

---

## 2. 信息架构与数据模型

```
<库根目录>（默认 %USERPROFILE%\Documents\MarkNote，可用 --root= 指定）
├─ 工作/
│  ├─ 周报/
│  │  └─ 2026-W49.md
│  └─ 会议纪要.md
├─ 生活/
│  └─ 读书笔记.md
└─ .trash/            删除的笔记/文件夹按时间戳挪到这里（可恢复）
```

- **文件夹 = 目录，笔记 = .md 文件**，没有数据库、没有专有元数据；笔记标题 = 文件名（去掉 `.md`）。
- 扫描策略：启动 + 每次增删改后重建树（几千个文件量级完全够用，也避免「索引与磁盘不一致」这类最烦人的 bug）。
- 编码统一 UTF-8（读时忽略 BOM，写时不写 BOM），换行落盘统一 LF（对外是标准 Markdown；内部 EDIT 控件用 CRLF，做一次转换）。
- 不做「库内全文索引」：搜索按需遍历 `.md`，命中标题或正文即可，几千篇笔记的耗时可忽略。

---

## 3. 交互设计（操作方便是第一优先级）

界面是 OneNote 的三段式：**左边目录树 / 中间编辑 / 右边实时预览**，没有标签页、没有模态框。

| 场景 | 操作 | 说明 |
| --- | --- | --- |
| 新建笔记 | `Ctrl+N` 或工具栏「＋ 笔记」 | 直接把「未命名笔记.md」建在当前文件夹，光标立刻进正文，**无弹窗** |
| 新建文件夹 | `Ctrl+Shift+N` | 建完直接进入树内联改名状态，回车即定 |
| 归类 | 树里拖拽/选中文件夹后 `Ctrl+N` | 笔记跟着文件夹走，磁盘上就是目录 |
| 保存 | 自动（停止输入 700ms）、切笔记时、关窗时 | `Ctrl+S` 立即落盘；状态栏实时显示「已保存 / 编辑中」 |
| 查看 | 右侧实时预览，`F9` 在 编辑 / 分栏 / 预览 三态切换 | 单栏模式给窄屏/专注写作 |
| 改名 | `F2` 树内联改名 | 改文件名即改标题 |
| 删除 | `Delete` | 进 `.trash`，不弹确认框（可恢复） |
| 搜索 | `Ctrl+F` → 输入 → 回车；`Esc` 清空 | 结果以扁平列表展示，标题/正文都命中 |
| 常用格式 | 工具栏 `H1 H2 B I 列表 代码 引用 链接` | 选中文字直接包裹 Markdown 标记，不用记语法 |

状态提示全部放在标题栏与底部状态条（字数、行数、保存状态），不打断输入。

---

## 4. AI 可读可操作（win32-ai-ui-bridge）

程序内嵌本机 HTTP 桥接（`127.0.0.1:8086`，可 `--ui-port=` 改，`--ui-token=` 加鉴权），Agent 用 `/capabilities → /ui-tree → /action → /state` 的闭环操控窗口，不用截图猜像素。

控件 id（稳定字面量，禁止用显示文字）：

| id | role | 作用 |
| --- | --- | --- |
| `btn.new_note` / `btn.new_folder` | button | 新建笔记 / 文件夹 |
| `btn.save` / `btn.rename` / `btn.delete` | button | 保存 / 改名 / 删除到回收站 |
| `btn.mode` | button | 循环 编辑→分栏→预览 |
| `btn.fmt_h1` … `btn.fmt_link` | button | 插入 Markdown 标记 |
| `edit.search` / `btn.search` | textbox / button | 搜索 |
| `tree.notes` | tree | 目录树（`items` 为扁平化路径，`select` 支持索引或文字包含） |
| `edit.markdown` | textbox | 正文编辑区（`set_text` / `get_text`） |
| `chk.autosave` | checkbox | 自动保存开关 |
| `lbl.title` / `lbl.path` / `lbl.status` / `lbl.tip` | label | 标题 / 路径 / 保存状态 / 快捷键提示 |

`/state` 暴露业务真值（断言只认这里，不认控件文字）：

```json
{ "root": "C:\\Users\\me\\Documents\\MarkNote", "note_count": 12, "folder_count": 3,
  "current_path": "工作/会议纪要.md", "dirty": false, "autosave": true,
  "view_mode": "split", "chars": 812, "lines": 34,
  "search_query": "", "search_hits": 0, "saved_ms": 1765432100123, "trash_count": 1 }
```

三条铁律照做：控件操作只在 UI 线程（HTTP 线程只 `PostMessage`）、每个控件有稳定 id、必须有 `/state`。

---

## 5. 模块划分

| 文件 | 职责 | 依赖 |
| --- | --- | --- |
| `src/main.c` | 窗口、布局、树、编辑/保存、快捷键、设置持久化 | user32/comctl32 |
| `src/md.c` | Markdown → RichEdit 富文本（不自造解析器给编辑器，只做显示层） | riched20 |
| `src/bridge.c` | HTTP/JSON、控件注册表、白名单动作、`/state` provider | ws2_32 |
| `build.ps1` | 一键构建（MinGW gcc，含 manifest） | gcc/windres |

`UI_BRIDGE_ENABLE` 不定义时 `bridge.c` 退化为空实现，可产出无桥接的精简包（发布给不想开端口的人）。

---

## 6. 里程碑

- **P0（本次交付）**：目录树、增删改、自动保存、实时预览、搜索、快捷键、AI 桥接全套、单 exe。
- **P1（未做，接口已留）**：表格/图片预览、全文检索倒排、多窗口、拖拽移动节点、暗色主题、分栏拖拽。

## 7. 验收标准

1. 全量构建 0 warning / 0 error。
2. 桥接闭环：`capabilities` 动作全命中、`set_text` 后 `/state.dirty=true` 且 700ms 后落盘为文件、`new_note`/`new_folder` 后 `note_count`/`folder_count` 递增、`select` 切换笔记后 `current_path` 变化、`check` 关自动保存后不再自动写盘。
3. 磁盘校验：新建的 `.md` 内容与 `get_text` 一致，UTF-8/LF。
4. 手工项：`Ctrl+N`、`F2`、`Delete`、`F9`、`Ctrl+F` 各自可用（无模态框阻塞）。

## 8. v1.1 增量：打开任意目录 + 编辑区占空比最大化

**目标**：把编辑区还给人，其他所有区域都能让位；笔记库不再写死在启动参数里。

### 8.1 打开目录（换库）

- 工具栏首个按钮「打开」/`Ctrl+O` → 系统「浏览文件夹」对话框（`SHBrowseForFolderW`，`BIF_NEWDIALOGSTYLE`）。
- 选中目录即切换笔记库：清空当前笔记与搜索框、`ensure_dir(root\.trash)`、重扫目录树、刷新标题栏与路径、`save_settings()` 记住该库。
- 下次启动无 `--root=` 时自动打开上次的库；`--root=` 优先于记忆值（`g_rootFromArgs`）。
- 关键坑：`BIF_NEWDIALOGSTYLE` 必须先 `CoInitializeEx(APARTMENTTHREADED)`，否则对话框直接返回 NULL、看起来像"点了没反应"。

### 8.2 三层可折叠（编辑区优先）

| 折叠层级 | 入口 | 效果 | 编辑区变化（1440px 窗口实测） |
| --- | --- | --- | --- |
| 目录树 + 搜索栏 | `Ctrl+B` / 工具栏「目录 ◀」 | 侧栏整块让位 | 1056px → 1356px |
| 预览 | `F9` 三态（编辑 / 分栏 / 预览） | 分栏时编辑:预览 = 3:2；预览态全给预览 | 编辑独占 ~1356px |
| 全部 chrome | `F11` 专注模式 | 标题、工具栏、状态栏、侧栏、预览一起隐藏，只剩正文 | 满窗（约 1372×830） |

- 默认视图改为「编辑」（`view=0`），不再默认分栏：第一次打开就是最宽的编辑区，需要对照时 F9。
- 折叠状态持久化：`state.ini` 的 `sidebar`、`view`；`focus` 只在本次会话生效（避免下次启动以为窗口坏了）。
- `/state` 新增 `sidebar`、`focus` 两个布尔字段，桥接可直接断言布局状态。
- 新控件 id：`btn.open`（打开）、`btn.sidebar`（折叠目录）；控件总数 24 → 26。

## 9. v1.2：按产品标准补的硬要求

原则：**能不丢数据就不丢，能不互相踩就不踩，出错要说清原因**。

### 9.1 数据安全

- **原子写**：`write_text()` 一律写 `<file>.~new` → `FlushFileBuffers` → `MoveFileEx(REPLACE_EXISTING|WRITE_THROUGH)`。中途崩溃只会留下临时文件，不会出现半个 `.md`。
- **单实例**：`Local\MarkNote.SingleInstance.v1` 互斥量。第二个进程不建窗口、不绑端口，用 `WM_COPYDATA` 把 `--root` 递给已运行实例后退出。
- **外部修改**：`IDT_WATCH` 每 1.5s 比较当前笔记 mtime。干净 → 静默重载；脏 → 状态栏警告、不覆盖。
- **删除撤销**：`move_to_trash` 记下「原路径 / 回收路径 / 相对路径」，`undo_delete` 反向搬回并清空撤销位。

### 9.2 正确性

- **换行规范化**：HTTP `set_text` 传入的裸 `\n` 在写入 RichEdit 前统一成 `\r\n`（RichEdit 以 CR 分段，否则多行会挤成一行）。
- **编码回退**：UTF-16LE BOM → 按宽字符读；非合法 UTF-8 → 用 `CP_ACP`（GBK）再试；空文件不当错误。
- **换库优先序**：`--root=` > `state.ini` 记忆值（`g_rootFromArgs`），切换库时清空当前笔记/搜索并重建标题。

### 9.3 产品表面

- **菜单栏**：文件（新建/打开目录/在资源管理器显示/刷新 F5/保存/退出）、编辑（撤销删除/改名/删除/查找）、视图（编辑/分栏/预览/折叠目录/专注）、帮助（快捷键与关于）。
- **树右键菜单**：新建笔记、新建子文件夹、重命名、删除、撤销删除、在资源管理器中显示。
- **关于对话框**：版本、库路径、桥接端口、快捷键、保存与编码策略。
- **VERSIONINFO**：1.2.0.0；构建时 `windres -c 65001`，否则中文变乱码。
- **空编辑器 CUE**：`EM_SETCUEBANNER` 提示「Ctrl+N 新建笔记，或从左侧选一篇开始写」。

### 9.4 自动化契约变化

- `/state` 仍为原字段 + `sidebar`/`focus`；控件 id 26 个不变。
- 探针扩到 31 项（新增原子写残留、外部修改重载、布局折叠三项）。
- 菜单/撤销/单实例/GBK 属 Win32 消息级用例，记录在 `docs/TEST-REPORT.md` 第 3 节。

---

## 10. v1.3 渲染视图架构

### 10.1 分层
```
main.c        窗口、目录树、编辑器、命令、布局        （纯 C，不依赖 C++）
md.c          轻量 Markdown -> RichEdit 富文本         （原生预览用）
webview.cpp   WebView2 宿主（C++/COM，对外只有 5 个 C 函数）
web/preview.html + marked + mermaid                  （渲染用，离线）
```
`main.c` 只 `#include "webview.h"`，接口是：

```c
int   wv_available(void);
void *wv_create(HWND parent, const wchar_t *webDir, const wchar_t *userDataDir);
void  wv_render(void *h, const char *mdUtf8, const wchar_t *baseUrl);
void  wv_resize(void *h, int w, int h);
void  wv_destroy(void *h);
```

渲染页的协议只有一条：宿主 `PostWebMessageAsJson({"type":"render","md":...,"base":...})`，
页面收到后 `marked.parse` + `mermaid.run`。**页面不知道文件系统**，图片全靠 `base` 拼 `file:///` URL，
这样渲染层没有权限问题，也不需要本地 HTTP 服务。

### 10.2 关键实现决定
1. **动态加载**：`LoadLibraryW(WebView2Loader.dll)`，找不到就退化成原生预览，绝不让主程序起不来。
2. **放最后创建**：`wv_create` 在 `ShowWindow` 之后调用；创建前先 `CoInitializeEx(APARTMENTTHREADED)`，
   否则 Edge 的初始化会在没有 COM 的线程上卡住（实测：窗口永不显示，端口也不监听）。
3. **hWnd 挂在隐藏的 Static 上**：`preview.rendered` 这个子窗口只做容器，WebView2 的 controller 用 `put_Bounds` 跟随布局。
4. **静态链接 C++ 运行时**：`-static -static-libgcc -static-libstdc++`。
   之前 exe 依赖 `libstdc++-6.dll`，在没配 PATH 的机器上会弹系统错误框——表现为「双击没反应」。
5. **MinGW 没有 `__declspec(uuid)`**：两个 COM handler 的 IID 在 `webview.cpp` 里手写成常量。
6. **启用开关**：`MARKNOTE_DISABLE_WEBVIEW=1` 跳过 WebView2；`ICoreWebView2Settings` 关掉右键菜单、DevTools、状态栏、缩放。

### 10.3 桥接契约变化（1.2 -> 1.3）
- 新增控件：`btn.render`（原文/渲染切换）、`btn.image`（插入图片文件）、`btn.paste_image`（粘贴剪贴板图片）、`preview.rendered`（渲染容器）
- `/state.view_mode` 增加取值 `rendered`
- 控件总数 26 -> 31

### 10.4 仍未做的（OneNote 对照）
手写墨迹、录音、多窗口、页面级层级（笔记本/分区/页）、附件预览、云同步、导出 PDF/HTML。
这些都在 `docs/PRODUCT-READINESS.md` 里列为后续项，没有假装做完。

---

## 11. 渲染视图的编辑模型（1.4）

### 11.1 为什么不给渲染层写权限
渲染页是 HTML，看起来"改 DOM 就是改文档"最自然。但这条路有三个问题：
DOM 是渲染产物，`contenteditable` 一开，用户改的是 `<table>` 而不是管道表格，回写 Markdown 需要一套逆向转换，
而且每次重渲染都会丢光标。等于把一个文本编辑问题变成富文本序列化问题。

所以 1.4 的边界是：**渲染层只负责"看见"和"发出意图"，所有修改仍然落在源码缓冲区。**

```
渲染页 contextmenu -> chrome.webview.postMessage({type:'contextmenu', cmd:'h2'})
      -> 宿主 WebMessageReceived -> PostMessage(hwnd, WV_WM_CONTEXT_MENU, 0, cmdPtr)
      -> UI 线程弹菜单 / 直接执行 insert_snippet()
```

菜单本身用原生 `TrackPopupMenu`，不是 HTML 菜单：键盘可用、跟随系统主题、多屏缩放正确，
也省掉一套自绘样式。

### 11.2 插入位置的语义
- 在**源码视图**插入：插在光标处（尊重用户的位置）
- 在**渲染视图**插入：追加到文末。理由：渲染视图没有"光标"这个概念，
  硬要按滚动位置猜插入点会插错地方；而"我要在笔记最后加一段"是绝对多数场景。
- 两种情况的收尾一致：切分栏、光标落到块尾、`save_note_direct()`、`render_rendered()`。

### 11.3 可测性
每个插入命令都有一个 1×1 的隐藏按钮（`cmd.ins_h1` … `cmd.ins_datetime`），
桥接点击即可驱动，不需要模拟右键和菜单。这让"插入 12 种结构"变成可自动化的断言，
而不是只能靠人肉点。隐藏按钮不参与布局，也不可见，但 `IsWindowEnabled` 为真，
所以桥接的 `click` 能打通——这条是探针 37 在守。

### 11.4 已知取舍
- 渲染视图里不能直接改一个字（要改就双击标题跳源码，或 Ctrl+E）。真正的"就地编辑"
  需要 DOM↔Markdown 双向映射，属于 2.0 的工程量，不假装做了。
- 每次插入后重新渲染整篇，文档在几十万字符级会有 ~150ms 的滞后，可接受。

---

## 12. 多位置工作区（1.5）

### 12.1 为什么不是"多开窗口"
需求是"同时打开多个目录 + 任意路径的 .md"。最省事的做法是每个库开一个进程/窗口，
但那会带来三份状态（当前笔记、搜索、回收站）、三套快捷键焦点，以及"我到底在哪个窗口"的困惑。
一个窗口 + 多个位置，才是 OneNote 里"多个分区并列"的等价物。

### 12.2 绝对路径是这次重构的支点
1.4 里 `rel` 是相对 `g_root` 的，`rel_to_full()` 负责拼。1.5 不删除这套函数，
而是让它们**幂等**：

```c
static void rel_to_full(const wchar_t *rel, wchar_t *out, int cap)
{
    if (path_is_abs(rel)) { copy as-is; return; }
    wjoin(out, cap, g_root, rel);   /* 只剩 ".trash" 这类内部相对路径走这里 */
}
```

代价是所有路径比较必须改成大小写不敏感（`path_eq`），否则 `C:\A` 与 `c:\a` 会被当成两篇笔记。
这一条在 12 个比较点上都改过，是本次最容易漏的地方。

### 12.3 树的构建
`rebuild_tree()` 从"build_dir(空)"变成"对每个位置：目录→建根节点+递归；文件→建一个叶子"。
隐藏判定放在 `build_dir()` 和 `collect_matches()` 的儿童循环里（而不是 `list_entries`），
因为那里才知道完整路径。

### 12.4 删除语义的三级划分
统一"删除=移到回收站"会在位置这一层造成灾难（右键一个位置 → 整个目录进 .trash）。
所以按对象分三级（见 README 表格），并在 `action_delete()` 里最先判断 `isRoot`。
这条规则也写进了产品文档，避免以后有人"顺手统一"。

### 12.5 仍然没做的
多窗口/并排看两篇、位置分组（把 5 个位置收进一个"笔记本"）、每个位置独立的排序与图标、
最近打开列表。这些都属于"位置多了以后"的问题，等位置数量真的上去再做。

## 13. 1.6：把"位置多了以后"的问题补上

### 13.1 最近打开放在树里，还是放进菜单
放进菜单（`文件 > 最近打开 ▸`）实现最省事，也不会和树里的节点重名。
但用户的操作路径变成两次点击 + 一次扫视，和"OneNote 一点就回去"的体验相反。
所以仍然放在树顶，代价是要处理三件事：

1. **重名**：最近条目显示成 `位置 / 子路径`，正文条目只显示文件名。
   两者 rel 相同，语义不同——最近条目是"快捷方式"，正文条目是"位置里的东西"。
2. **动作语义**：快捷方式不能成为"删除无效"的死角。`action_delete()` /
   `action_remove_from_list()` 对最近条目一律按真实文件处理，删完再把
   它从最近里摘掉。
3. **刷新**：每点一篇就 rebuild 一次树会闪。`recent_add()` 改成返回
   "集合是否变化"——只有新条目进来才 `PostMessage(WM_MN_REFRESH)` 重建，
   仅顺序变化不重建。

范围限定在当前打开的位置里（`root_owning() >= 0`）。跨库的最近文件放在
工作区树里会让"这到底在不在我的库里"变得含糊；真要跨库找文件，用
`Ctrl+Shift+O`。

### 13.2 折叠的真相：两个 TreeView 陷阱
`rebuild_tree()` 里原来是 `tree_add(..., expand=1)`，而 `tree_add()` 在
`TVM_INSERTITEM` 之后立刻 `TVM_EXPAND`——此时子节点还没插入，
**TVM_EXPAND 直接是空操作**。表现是：第一次打开的库，根节点是收起的。

修法：`tree_add` 只负责插入，调用方在 `build_dir()` 之后再决定是否展开。

第二个坑：`TVM_ENSUREVISIBLE` 会展开全部父节点。折叠全部 → 选中项还在
被折叠的子树里 → 代码为了"让它可见"把树又展开了，折叠按钮看起来没反应。
修法：加 `g_noAutoExpand`，折叠全部时置 1，`expand + ensurevisible` 全部跳过；
用户手动展开任一位置时清 0（`TVN_ITEMEXPANDEDW` 里判断）。

「是否全部折叠」也不再靠计数器推断，而是逐位置查 `collapsed_has()`：
计数器和真实树状态一旦不同步，快捷键就会变成"永远在展开"。

### 13.3 导出：为什么 HTML 用模板拼接，PDF 用 WebView2
HTML 导出没有走"抓 WebView2 的 DOM"这条路。抓 DOM 要处理异步回调、
相对图片路径、以及"抓的时候渲染完没有"，而且导出物会带上当前窗口的
滚动状态。改成拿 `preview.html` 当模板、把 marked（必要时 mermaid）
内联、把 markdown 用 JSON 转义后塞进一个 `postMessage` 引导脚本：
文件打开即渲染，和软件里看到的一致，且完全离线。

转义要特别处理 `<` `>`（`\u003c`），否则笔记里出现 `</script>` 会提前
终止脚本块——这是拼接式导出最典型的坑。

PDF 直接调 `ICoreWebView2_7::PrintToPdf`，打印的就是当前文档。
顺序必须是"先 render，再延时打印"：`wv_render()` 只是把消息投递给页面，
marked 和 mermaid 都是异步的，立刻打印会得到半成品。900ms 是实测的折中。

### 13.4 第二个窗口：为什么是槽位而不是多文档
真做多文档要把 `g_curNote`、`g_editor`、`g_tree` 全部对象化，等于重写。
`--new-instance` 的成本只有三处：互斥量按槽位命名、配置按槽位分文件、
命令行认这个开关。用户得到的是"两个独立窗口，可以并排看两篇"，
内部实现仍然是"一个进程一个工作区"，边界清楚。

### 13.5 文件关联的诚实边界
`HKCU\Software\Classes\.md` 只在没有 UserChoice 时生效。写注册表很容易，
但"点了没反应"比"没这个功能"更伤。所以注册成功后状态栏明确写出
"若系统仍用别的程序，去默认应用里选一次"，并在 README 里重复一遍。

### 13.6 仍然没做的
- 拖动排序 / 拖动移动笔记：TreeView 拖放与自定义顺序、折叠状态互相干扰，
  收益不抵风险；用 Ctrl+Alt+↑↓ 和"新建到选中文件夹"覆盖同样的需求。
- 并排看两篇（同一个窗口内）：现在靠两个窗口。真正的分屏编辑器需要
  第二套编辑器 + 第二份 dirty 状态，属于下一版。
- 导出 Word / 图片、打印预览、目录大纲侧栏。
