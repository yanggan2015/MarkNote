# MarkNote 1.10.0 交付状态

## 版本与产物

| 项目 | 路径 | 大小 | 版本 |
| --- | --- | --- | --- |
| 完整版 | `build\MarkNote.exe` | 1,344,713 B | 1.10.0.0 |
| 精简版 | `build\MarkNote-slim.exe` | 1,210,499 B | 1.10.0.0 |
| 绿色包 | `dist\MarkNote-1.10.0-win64.zip` | 1,951,772 B | 1.10.0 |

绿色包 SHA-256：

```text
1568F186DC0BE99F4725DB30585FBCCF267C802454F9AA82A0D9DC6157B6E201
```

包内包含 `MarkNote.exe`、`MarkNote-slim.exe`、`README.txt` 和 `web\`（`preview.html`、marked、mermaid、WebView2Loader）。

## 本轮功能

1. 菜单栏新增「格式」菜单，按 6 个格式族勾选目录显示的文本类型；默认仅 Markdown（`formats=15`）。
2. 52 个扩展名使用 64 位掩码持久化到 `state.ini` 的 `[app] formats=`，重启恢复。
3. 目录、最近打开、搜索、单文件工作区全部按启用集合过滤；PDF/DOCX 不进入文本表。
4. 非 Markdown 文件保留扩展名作为标题/树标签；改标题时保留原扩展名。
5. 原生纯文本预览新增 `md_render_plain`：CJK 用中文字体，代码类用等宽字体，不再按 Markdown 解析。
6. WebView2 预览支持 `markdown` / `text` / `code` / `html` 四种模式；HTML 先移除脚本、iframe、style、事件属性和 `javascript:` 链接。
7. 「打开文件」筛选器由格式表动态生成；直接打开未勾选格式的文件会自动启用其整族。
8. 默认字号统一为 11pt，修复全新配置下布局回归的默认值不一致。
9. 新增 `tools/probe_formats.py`（17 项）以及格式菜单桥接命令 `cmd.fmt_*`。

## 验证

最终源码在 1.10.0 构建上运行：

| 套件 | 结果 |
| --- | --- |
| 核心 `probe.py` | 43 / 43 |
| 布局 `probe_layout.py` | 10 / 10 |
| 标题 `probe_title.py` | 12 / 12 |
| 视图 `probe_view19.py` | 11 / 11 |
| 数据安全 `probe_safety.py` | 13 / 13 |
| 目录树/分屏 `probe_v17.py` | 18 / 18 |
| 文本格式 `probe_formats.py` | 17 / 17 |
| **合计** | **124 / 124** |

构建使用 MSYS2 mingw64 `gcc/g++ -O2 -Wall -Wextra`，完整版与精简版均 0 warning / 0 error。

截图：`build\ui110-formats.png`（1280×820，格式全部启用、Markdown 分栏）。

## 已知边界

- 不解析 `.pdf`、`.docx`、`.xlsx` 等二进制文档；它们仍用系统默认程序查看。这是为了避免把 ZIP/OLE 容器当文本读写导致损坏。
- HTML 渲染是只读且清理过的，不执行页面脚本、不加载外部样式表。
- “格式”是目录显示过滤，不是文件类型转换；不会改变磁盘文件扩展名。
- 若取消勾选当前文档所属的格式族，文档保持打开，状态栏会说明“当前文档仍打开，但已不在目录中”，不会强行关闭丢失编辑内容。
- 格式族是整组开关；暂未提供单扩展名级勾选。当前 52 个扩展名分成 6 族，避免菜单出现五十多个复选框。
