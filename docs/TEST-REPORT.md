# MarkNote 测试报告（v1.2）

- 被测程序：`build\MarkNote.exe`（v1.2.0.0，含 AI 桥接）、`build\MarkNote-slim.exe`（精简包）
- 日期：2026-12-11　环境：Windows 本机，MinGW gcc 16.2.0，DPI 100%
- 方法：HTTP 桥接驱动真实窗口（非桩）+ Win32 消息级/文件系统级验证

## 1. 构建

| 项 | 结果 |
| --- | --- |
| 全量包 `-Wall -Wextra` | 0 warning / 0 error |
| 精简包 | 0 warning / 0 error，`nm` 中 `ui_bridge*` 符号 0 |
| 资源 | `windres -c 65001`（否则 VERSIONINFO 中文乱码） |
| 版本信息 | `MarkNote 墨记` / `1.2.0.0` / `OneNote 式 Markdown 笔记本` |

## 2. 桥接自动化：31 项全过

```
SUMMARY: 31 passed, 0 failed        # C:\mn-test10 全新库
```

覆盖：ping / capabilities / ui-tree / state、新建笔记与文件夹、set_text→dirty→700ms 落盘、磁盘 UTF-8/LF 逐字节一致、get_text 回读、树切换、关自动保存不写盘、手动保存、视图三态、搜索、删除进 `.trash`、400/404、日志、文件夹归类、预览去标记、**66,009 字符**笔记（set 0.47s / save 0.73s）、折叠目录树编辑区 961→1236px、展开复原、新控件与状态字段、**原子保存无临时文件残留**、**外部修改自动重载**。

## 3. Win32 / 文件系统级专项

| # | 用例 | 结果 |
| --- | --- | --- |
| A | 菜单栏存在且结构正确 | `GetMenu` 4 个顶级菜单：文件 10 项 / 编辑 6 项 / 视图 6 项 / 帮助 1 项；编辑菜单 id=219 即"撤销删除 Ctrl+Alt+Z" |
| B | 删除可撤销 | 新建→删除（文件消失，`.trash` +1）→`WM_COMMAND(219)`→文件回到原位，状态栏"已恢复刚才删除的条目" |
| C | 打开任意目录（换库） | 系统「浏览文件夹」真实弹出（`#32770`）；选 `C:\mn-test5` 后 `/state.root` 切换、`note_count=1 folder_count=2`、标题栏同步；重启自动回到该库 |
| D | 单实例 + 换库 | 第二次启动进程立即退出（进程数 1→1），首个窗口经 `WM_COPYDATA` 切到 `C:\mn-test8` |
| E | GBK 老文件 | 以 GBK 写入的 `.md` 打开后中文正常（`# 老文件 / 这是 GBK 编码保存的笔记…`），保存后转 UTF-8 |
| F | 多行文本注入 | 修复前 LF 被 RichEdit 吞掉、8 行挤成 1 行；修复后 `/state.lines=8`，界面按段渲染 |
| G | 编码回退边界 | 空文件、UTF-8、UTF-8 BOM、GBK 四种输入均可打开（空文件不报读失败） |
| H | 关于对话框 | 显示 1.2.0、库路径、端口、快捷键、保存与编码策略 |

## 4. 手工确认项（自动化未覆盖）

1. 真实鼠标点「打开」后在对话框里逐级浏览（当前用消息填路径后回车）。
2. 拖拽改变窗口尺寸时折叠/专注布局的跟随。
3. 150% / 200% 缩放下的间距观感。
4. 右键菜单、菜单栏在真机上的点击手感（已用 `GetMenu` / `TrackPopupMenu` 代码路径验证，未做真鼠标回归）。

## 5. 已知限制

- 外部新增/删除文件不在目录树里实时体现，需 `F5` 刷新（当前笔记的外部修改会自动重载）。
- 图片粘贴、导出、拖拽移动节点未实现（见 `PRODUCT-READINESS.md`）。
- 未签名、无安装包、无自动更新。

## 6. 复现

```powershell
cd C:\Users\huawei\Doubao\chats\2026-12-11\new-chat\marknote
py -3 tools\probe.py --port 8117 --root C:\mn-test10
```

---

# 1.3.0 测试报告（渲染视图 / 图片 / 打包）

## 1. 构建

| 产物 | 命令要点 | 结果 |
| --- | --- | --- |
| build\MarkNote.exe | gcc + build\webview.o + build\app.res.o，`-static -static-libgcc -static-libstdc++` | 0 warning / 0 error，1,163,053 B |
| build\MarkNote-slim.exe | 去掉 `-DUI_BRIDGE_ENABLE` | 0 warning / 0 error，944,077 B，`nm` 中 `ui_bridge*` = 0 |
| dist\MarkNote-1.3.0-win64.zip | exe + web\ + README.txt | 1,487,296 B |

依赖检查：`objdump -p` 只剩系统 DLL（COMCTL32 / GDI32 / KERNEL32 / msvcrt / ole32 / SHELL32 / SHLWAPI / USER32 / WS2_32），
没有 libstdc++-6.dll、libgcc_s_seh-1.dll。

## 2. 探针（tools\probe.py）

`SUMMARY: 35 passed, 0 failed`，在 `C:\mn-test12`（源码树 exe）和 `C:\mn-test13`（dist 解压副本）各跑一次，结果一致。

1.3 新增四项：

| # | 断言 | 实测 |
| --- | --- | --- |
| 31 | 点击 btn.render 后 view_mode = rendered | rendered |
| 32 | preview.rendered 可见、edit.markdown 隐藏 | True / False |
| 33 | 再点一次回到原文 | editor |
| 34 | btn.image、btn.paste_image 已注册；面包屑带分隔符 | True True C:\mn-test13\新建文件夹/未命名笔记.md |

## 3. 渲染能力实测（人工 + 截图）

用 `C:\mn-test11\图片示例\` 里的两篇笔记验证：

- 标题 / 粗体 / 斜体 / 行内代码 / 链接：正常
- 表格、任务清单（- [x]）、引用块、代码块：正常
- 本地图片（相对路径 banner.png）：正常显示，尺寸按页面宽度
- Mermaid flowchart LR、sequenceDiagram、pie：三张图都渲染出来（截图 build\v13-mermaid.png）
- 粘贴截图：`Clipboard.SetImage` 后点 btn.paste_image → `attachments\20261211-093429.bmp`（64,854 B）生成，
  编辑器字符数 375 → 417，渲染视图里图片正常出现（截图 build\v13-paste.png）

## 4. 启动鲁棒性

- 连续 4 次「启动 → 等端口 → 强杀 → 再启动」：4/4 都在 2 秒内起来，`stage: wv ready`
- 静态链接前的问题记录：exe 依赖 libstdc++-6.dll，PATH 里没有 mingw 时双击会弹系统错误框，
  表现为进程存在但无窗口、桥接端口不监听。已通过静态链接消除。
- COM 未初始化的问题记录：`CreateCoreWebView2EnvironmentWithOptions` 在 STA 未初始化的线程上会卡死不返回，
  表现为进程存在、窗口不显示。已在调用前 `CoInitializeEx(APARTMENTTHREADED)`。

## 5. 已知限制

- WebView2 Runtime 缺失时渲染视图不可用（其它三个视图正常）；可用 MARKNOTE_DISABLE_WEBVIEW=1 彻底跳过。
- 粘贴的截图存为 BMP（无压缩），大截图体积偏大；后续可换 PNG/WIC。
- 渲染视图刷新是 150ms 防抖，超大文档（数十万字符）输入时渲染会滞后。
- 渲染页不执行文档里的脚本（marked 默认不渲染原始 HTML），这是刻意的安全选择。

---

## 6. 1.4 增量（渲染视图插入）

执行环境：Windows 11 x64，MinGW gcc 13，本机 127.0.0.1 桥接驱动。

### 6.1 自动化探针（38 项，源码树与打包产物各跑一次）

| # | 断言 | 结果 |
| --- | --- | --- |
| 31 | `btn.render` 切到渲染视图 | PASS |
| 32 | 渲染宿主 `preview.rendered` 存在且编辑区隐藏 | PASS |
| 33 | 切回 Markdown 原文 | PASS |
| 34 | 图片入口 / 路径面包屑正确 | PASS |
| 35 | 渲染视图插入标题 → 自动切分栏，字符数 210→221 | PASS |
| 36 | 插入代码块 / Mermaid 模板 → 字符数 312 | PASS |
| 37 | 12 个插入命令控件全部注册 | PASS |

`SUMMARY: 38 passed, 0 failed`（`C:\mn-test18` 源码树、`C:\mn-test19` 解压后的 1.4.0 包）

### 6.2 插入结果的人工核对（截图 + 磁盘）
`C:\mn-test15\插入测试.md` 插入后落盘内容顺序正确：

```
# 插入测试
已有段落。
## 二级标题
```c
int main(void) { return 0; }
```
| 列 1 | 列 2 |
| --- | --- |
| 值 1 | 值 2 |
- [ ] 待办事项
- [ ] 第二项
```mermaid
graph TD
  A[开始] --> B[结束]
```
---
2026-12-11 09:45
```

### 6.3 两个 bug 的复现与回归
- **插到文档开头**：初版 `EM_REPLACESEL` 未先 `EM_SETSEL`，`## 二级标题` 出现在 `# 插入测试` 之前。
  改成先置选区后回归通过（探针 35 用"字符数递增 + 首行仍是 `# `"两条断言守住）。
- **连续插入互相覆盖**：初版插入后选中占位符，第二次插入替换掉第一次的块。
  改成光标落在块尾后，连插 6 种结构顺序正确。

### 6.4 分栏渲染一致性
1.4 把分栏右半从原生预览换成 WebView2。截图核对：同一篇文档在「分栏」与「渲染」里
表格边框、任务清单勾选框、Mermaid 图形完全一致。512KB 级文档在「预览」视图仍走原生路径，
保持秒开。

### 6.5 打包验证
`dist\MarkNote-1.4.0-win64.zip`（1,493,332 B）解压到干净目录，`--root` 新库启动，
38 项探针全过；exe 1,176,940 B，静态链接，`dumpbin` 等价检查（`objdump -p`）无
`libstdc++-6.dll` / `libgcc_s_*.dll` 依赖。

---

## 7. 1.5 增量（多位置工作区）

### 7.1 两套探针

| 探针 | 覆盖 | 结果 |
| --- | --- | --- |
| `tools\probe.py` | 单位置主流程 + 列表移除（38-42）+ 四视图循环 | 43 passed, 0 failed |
| `tools\probe_multiroot.py` | 两个目录位置 + 一个工作区外单文件 | 7 passed, 0 failed |

`probe_multiroot.py` 的七项：

```
[PASS] 1. 三个位置同时在线（两个目录 + 一个散落的 .md） -> roots=3 notes=3
[PASS] 2. 目录树一层就是各个位置 -> ['A', 'A笔记', 'B', '子目录', 'B笔记', '散落笔记']
[PASS] 3. 搜索跨位置（命中第二个位置里的笔记） -> 'B / 子目录/B笔记'
[PASS] 4. 搜索能找到工作区之外的单个文件
[PASS] 5. 选中散落文件即可编辑 -> chars=26
[PASS] 6. 移除一个目录位置（磁盘目录保留） -> roots=2 A_exists=True
[PASS] 7. 移除后其余位置不受影响
```

### 7.2 本轮修掉的真实缺陷
1. **F9 到不了渲染视图**：`cycle_view()` 用 `%3` 却已经有 4 种视图，永远跳过 mode 3。改成 `%4`。
2. **分栏模式下原生预览是空的**：预览控件在分栏里宽度为 0，`render_preview()` 仍往里灌文本，
   既浪费又污染 `preview.content` 的读数。现在只有「纯文本」模式才渲染。
3. **设置文件中文乱码**：`WritePrivateProfileStringW` 对无 BOM 的 ini 按 ANSI 写。
   实测写出的 `C:\mn-multi-extra\散落笔记.md` 变成 `ɢ��ʼ�.md`。改为自写 UTF-16。
4. **改名的位置不更新**：重命名一个位置（目录或单文件）后 `g_roots[]` 还指向旧路径，树会消失。
   现在 `rename_apply()` 里同步更新并 `save_settings()`。
5. **在位置外新建笔记会"消失"**：选中单文件位置按 Ctrl+N 时，新笔记建在它的父目录，
   但父目录不在工作区，看不见。现在回落到第一个位置。

### 7.3 打包验证
- `dist\MarkNote-1.5.0-win64.zip`（1,794,645 B）：`MarkNote.exe` 1,189,182 B + `MarkNote-slim.exe` 970,906 B + `web\`
- 解压到 `C:\mn-test29` 跑主探针：43 passed, 0 failed
- 版本资源：`FileVersion 1.5.0.0 / ProductVersion 1.5.0.0`
- 两个 exe 均 0 warning 0 error；slim 版 `nm` 中 `ui_bridge*` 符号数为 0
- 配置重启回归：移除一个位置 → 退出 → 无参数重启，`roots=2`，位置与中文路径原样恢复

## 8. 1.6 增量验证

### 8.1 测试套件
| 套件 | 覆盖 | 结果 |
| --- | --- | --- |
| `tools\probe.py` | 既有 43 项回归（新建/保存/搜索/四视图/删除/移除/大文件） | 43 / 0 |
| `tools\probe_multiroot.py` | 三位置并存、跨位置搜索、区外单文件、移除位置 | 7 / 0 |
| `tools\probe_v16.py` | 最近打开、折叠全部、导出 HTML/PDF、新窗口、.md 关联 | 14 / 0 |

`probe_v16.py` 的关键断言：
1. 打开笔记后 `/state.recent >= 1`，树顶出现「最近打开」，条目形如 `位置 / 路径`
2. 点最近条目能载入对应笔记
3. 导出 HTML：文件生成；内联 marked；含 Mermaid 的笔记体积 > 3 MB（mermaid 被内联）
4. 导出 PDF：`PrintToPdf` 成功，文件 > 2 KB（实测 63,526 B）
5. 新窗口：MarkNote 进程数 +1，且只有一个新进程（独立实例）
6. .md 关联：写 HKCU 成功、再点一次被移除（`reg query` rc != 0）
7. 折叠全部：位置节点 `TVIS_EXPANDED` 1 → 0 → 1
8. 清空最近：`/state.recent == 0` 且树里没有「最近打开」

### 8.2 这一轮抓到的 4 个真 bug
1. **折叠全部没反应**：`TVM_ENSUREVISIBLE` 会展开所有父节点，把刚折叠的
   树又打开了。改用 `g_noAutoExpand` 同时跳过 expand 和 ensurevisible。
2. **第一次打开的库，根节点是收起的**：`tree_add()` 在子节点插入前就
   `TVM_EXPAND`，空节点上这是空操作。改成子节点建完再展开。
3. **最近条目是删除死角**：选中「最近打开」里的条目按 Del，命中
   `isRecent` 早退分支，只把快捷方式摘掉、文件还在。现在按真实文件处理。
4. **移除后又从最近里冒回来**：从列表移除笔记后，它仍在「最近打开」下
   显示，看起来"移除失败"。现在两者一起清，桥接的按文本选中也改成
   "精确优先"，不会被 `位置 / 笔记` 的标签抢走。

### 8.3 打包验证（1.6.0）
- `dist\MarkNote-1.6.0-win64.zip`：1,857,042 B
  - `MarkNote.exe` 1,280,075 B / `MarkNote-slim.exe` 1,062,208 B
  - `web\{preview.html, marked.min.js, mermaid.min.js, WebView2Loader.dll}`
  - `README.txt`（5,697 B，含 1.6 全部新功能与快捷键）
- 解压到 `C:\mn-dist-check` 用**包里的 exe** 复跑主探针：43 passed, 0 failed
- 版本资源：`FileVersion 1.6.0.0 / ProductVersion 1.6.0.0`
- 两个 exe 均 0 warning；slim 版 `nm | grep ui_bridge` = 0
- 导出物实测：HTML 3,377,147 B（内联 mermaid）、PDF 63,526 B（含 Mermaid 图）

### 8.4 已知未覆盖
- 拖放排序、同一窗口内并排两篇：未实现（见 DESIGN §13.6）
- `.md` 关联在已有 UserChoice 的机器上会被系统覆盖：产品上只做到"注册 + 提示"
- 导出 HTML 在极端大文件（> 5 MB 正文）下没有做体积优化
