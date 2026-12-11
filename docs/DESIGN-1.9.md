# MarkNote 1.9 设计：标题即文件名

日期：2026-12-11  
版本：1.9.0.0  
目标：把 OneNote “按 Ctrl+N，直接给页面起名”的手感，落到纯 `.md` 文件上。

---

## 1. OneNote 的实际行为

查 Microsoft Support 的无障碍操作说明与 Q&A，OneNote 新建页面的路径是：

1. `Ctrl+N` 新建一页，默认名 `Untitled Page`（中文“无标题页”）。
2. **焦点直接落在页标题文本框**，不是正文。
3. 输入标题后按 `Enter`，页面命名完成，焦点进入正文。
4. 标题也显示在右侧页面列表；点标题区域可随时改名。
5. 如果标题留空，OneNote 会把正文第一行当作标题显示。

来源：

- Microsoft Support: *Use a screen reader to organize notebooks, sections and pages in OneNote*
- Microsoft Q&A: *Page Title*（“If you leave the title area blank, the first line of your notes automatically becomes the title”）

OneNote 的标题是页面元数据，页面存在 `.one` 容器里，所以标题和文件名无关。MarkNote 的存储单位就是 `.md` 文件，没有额外元数据，因此最自然的映射是：**页面标题 = 文件名（去掉 `.md`）**。

---

## 2. 映射决策

| OneNote | MarkNote 1.9 | 原因 |
| --- | --- | --- |
| 页面标题是元数据 | 标题 = `.md` 文件名 | 不引入 sidecar / front-matter，文件拿到任何编辑器都能用 |
| 标题在页面顶部 | 标题放在 46px 顶栏，编辑框就是标题 | 不额外占正文高度，仍然一眼可见、可点 |
| `Ctrl+N` 焦点在标题 | `Ctrl+N` 后标题框获得焦点并全选默认名 | 和 OneNote 完全一致 |
| 默认 `Untitled Page` | 默认 `未命名笔记.md` | 文件必须立刻有合法名字；默认名可被全选替换 |
| `Enter` 进入正文 | `Enter` 提交重命名并聚焦正文 | 一次按键完成“命名 + 开始写” |
| 标题空 → 正文第一行 | 标题空 → 保留 `未命名笔记` | 标题和文件名强绑定，不能因为正文第一行变化就偷偷改名 |
| 标题可随时改 | `F2` / 点标题 / 树内重命名三条路 | 保持旧习惯，不强迫用户学新入口 |

标题框复用原来的 `lbl.title` 位置，尺寸仍是 46px 顶栏内 32px 高；没有新增一行，编辑区高度不变。

---

## 3. 交互状态机

```
Ctrl+N
  └─ 创建 未命名笔记.md
     └─ 标题框 SetFocus + 全选
        ├─ 输入文字 + Enter ──► 提交：重命名文件 → 焦点正文
        ├─ 直接 Enter ────────► 保留默认名 → 焦点正文
        ├─ Esc ───────────────► 放弃修改 → 焦点正文
        └─ 点别处 / Ctrl+S / 关窗 ─► 先提交，再执行原动作
```

已有文档：

- 点顶栏标题 → 全选当前文件名 → 输入 → `Enter` 重命名。
- `F2`：当前页在树中是选中项时，进入标题框；若选中的是文件夹，则保持原来的树内联改名。
- 双击树节点改名仍可用；改名后标题框、路径、树标签同步。

---

## 4. 边界与安全规则

1. **先保存再改名**：若编辑器有未保存内容，先 `save_note_direct()` / `save_note2()`，保存失败则取消改名，避免“文件名变了、内容没落盘”。
2. **非法字符**：`\ / : * ? " < > |` 和控制字符替换为 `-`，去掉尾部空格与句点；空名回落到 `未命名笔记`；Windows 保留设备名 `CON/PRN/AUX/NUL/COM1-9/LPT1-9` 追加 `-`。
3. **不覆盖**：目标已存在时用 `unique_name()` 生成 `名称 2.md`、`名称 3.md`。
4. **双栏**：标题框跟随 `g_activePane`；改副栏标题只改副栏，主栏路径不变。改名后树仍选中主栏，不把副栏文档换到左边。
5. **单文件位置**：若当前笔记本身是一个“单文件位置”，改名后同步更新 `g_roots[i].path`、窗口标题和树根标签。
6. **最近打开**：旧路径移除，新路径置顶。
7. **外部改名**：不处理（Windows 没有可靠的文件级监听）；`F5` 刷新目录即可。
8. **大小写改名**：Windows 文件系统大小写不敏感，`abc` → `ABC` 视为同名，不执行重命名。

---

## 5. 实现位置

- `src/main.c`
  - `g_title` 从 `Static` 改为单行 `Edit`，子类化 `title_proc`。
  - `title_commit()`：清洗 → 保存 → `MoveFileExW` → 更新 `g_curNote` / `g_curNote2` / roots / recent → `rebuild_tree()` → `update_header()`。
  - `active_note_path()`：双栏时返回有焦点那一栏的路径。
  - `action_new_note()`：创建后 `SetFocus(g_title)` + `EM_SETSEL 0,-1`。
  - `action_rename()`：当前页 → 标题框；文件夹 → 树内联改名。
  - 隐藏桥接命令 `cmd.title_commit`，让自动化测试可以提交标题。
- `src/bridge.c`：未改协议；`lbl.title` 仍是稳定 id，角色从 label 变为 textbox，自动获得 `set_text/get_text`。
- `src/app.rc`：版本 1.9.0.0。

---

## 6. 验证

新增 `tools/probe_title.py`，12 项：

1. 标题控件是可编辑 textbox
2. 默认文档名 `未命名笔记.md`
3. 标题框显示默认名
4. 改标题即改文件名（旧文件消失、新文件存在）
5. 目录树立即显示新标题
6. 同名自动 `名称 2.md`，不覆盖
7. 非法字符安全替换且文件可创建
8. 清空标题回落默认名
9. Windows 保留名 `CON` 自动变 `CON-`
10. 双栏两篇不同文档
11. 焦点在副栏时标题框显示副栏文档
12. 改副栏标题只重命名副栏

回归：

- `probe.py` 43/43
- `probe_layout.py` 10/10
- `probe_v17.py` 18/18
- 构建 0 warning / 0 error

---

## 7. 未做 / 下一版

- **重命名撤销**：`Ctrl+Alt+Z` 目前只撤销删除，不撤销改名；可把改名加入撤销栈。
- **标题历史 / 自动补全**：OneNote 没有，暂不做。
- **正文第一行回退**：刻意不做，避免正文改动触发文件改名。
- **文件夹改名时同步打开笔记的路径**：既有问题，改名文件夹后 `g_curNote` 可能指向旧路径；应在下一版统一修。
- **标题长度**：当前截到 240 字符，未做超长提示。
