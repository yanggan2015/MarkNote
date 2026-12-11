# MarkNote 1.7 进度与完成度清单

- 构建：`build\MarkNote.exe`，1,296,501 B，gcc `-Wall -Wextra` **0 warning / 0 error**
- 回归：`probe.py` 43/43 通过（在 1.7 build 上实跑）
- 新功能探针：`probe_v17.py` 15/18 通过（详见"未完成"）

## 已完成（本版，有验证）

| # | 功能 | 证据 |
| --- | --- | --- |
| 1 | 双栏：同一窗口并排两篇，各自独立脏标记、独立保存 | probe_v17 #7–#10、#12 通过；`/state` 增 `dual/current_path2/dirty2` |
| 2 | 「在副栏打开」：右键/菜单把选中篇放右栏，左栏退回上一篇 | #7 `path2=C:\mn-v17\v17B.md`，主栏回到 A |
| 3 | 保存路由修复：按"最后编辑的窗格"保存，而非 `GetFocus()` | 代码已改（`g_activePane`），**待复跑 #11** |
| 4 | 拖拽移动笔记/文件夹（拖到文件夹即搬家，同名自动 ` (2)`） | 底层 `move_into()` 经 #3、#6 验证：文件真搬、当前路径跟随、树跟随 |
| 5 | 拖拽位置排序（插入线 + 上下移动） | 同一 `place_reorder()` 路径；手势未自动化 |
| 6 | 文件夹开合状态持久化（任意层级） | 展开侧验证通过（#16）；折叠侧见未完成 |
| 7 | 快捷键一览 `F1`、菜单「视图 → 双栏 / 在副栏打开」 | `cmd.keys`、`show_keys()` |
| 8 | 桥接扩展：`tree.notes` 支持 `expand`/`collapse`；新增 `cmd.move_into` + `edit.movedest`、`cmd.dual`、`cmd.dual_open`、`cmd.keys`、`cmd.assoc_settings` | `/capabilities` 可见 |

辅助改动：`state_repath()` 在移动/改名后同步 `recent/hidden/collapsed/expanded`；`after_move()` 同步主/副栏当前路径；`TVN_BEGINDRAG` + `WM_MOUSEMOVE/LBUTTONUP` + Esc 取消。

## 未完成（必须说清楚）

| # | 项 | 现状 | 下一步 |
| --- | --- | --- | --- |
| 1 | 折叠状态在"收起后重启"场景回弹 | probe_v17 #18 失败：收起后 `[expanded]` 未被清除、`[collapsed]` 未写入 | 已定位到 `TVN_ITEMEXPANDED` 处理未落盘，需在 handler 内直接写 ini 或改为"重建时快照整棵树状态" |
| 2 | 双栏显式保存复测 | #11 在修复前失败（焦点在按钮），`g_activePane` 修复后未复跑 | 重跑 `probe_v17.py` |
| 3 | 安装包 | 未做。仍是绿色 zip | `install.ps1` + 快捷方式 + 卸载项；再评估 IExpress 单文件 Setup |
| 4 | 拖拽手势的人工验证 | 只验证了同一移动函数，未用鼠标真拖 | 手动拖一次并截图 |
| 5 | 三套件全量复跑 + 打包 + 截图 | 只跑了 `probe.py` | `probe_multiroot.py`、`probe_v17.py`、`-Dist` 打包、解压复测 |
| 6 | 纯文本预览的表格/图片 | 设计上不支持（应急视图） | 可改为"渲染视图降级"，非必须 |

## 判断

- **可以日常用**：编辑、保存、目录管理、搜索、渲染、导出、多位置、多窗口、双栏（除保存路由待复测）。
- **不建议现在替换 1.6 对外发布**：折叠持久化有一处回归、安装包未做、全量回归未跑完。
- 下一步顺序：修 #1 → 复跑 #2/#4 → 全量三套件 → 打包 → 安装脚本。
