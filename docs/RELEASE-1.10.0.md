# MarkNote 墨记 1.10.0

MarkNote 是一个 Windows 原生、单 exe 的 OneNote 式 Markdown 笔记本：目录即结构，标题即文件名，笔记就是磁盘上的文本文件。

## 这次新增

- **「格式」菜单**：按 6 个文本格式族勾选左侧目录要显示的文件，默认仍只显示 Markdown。
  - Markdown：`.md` `.markdown` `.mdown` `.mkd`
  - 纯文本与日志：`.txt` `.text` `.log`
  - 数据与配置：`.json` `.jsonc` `.yaml` `.yml` `.toml` `.ini` `.conf` `.csv` `.tsv` `.xml`
  - 网页与样式：`.html` `.htm` `.css` `.scss` `.less`
  - 编程代码：C/C++/C#/Java/Python/JS/TS/Go/Rust/PHP/Ruby/Lua/SQL/Shell/PowerShell/Batch/Vue/Kotlin/Swift/Dart
  - 其他文档：`.rst` `.adoc` `.org` `.tex` `.textile` `.wiki`
- 勾选状态立即生效并记住；支持“启用全部文本格式”“仅显示 Markdown”“重新扫描目录”。
- 非 Markdown 文件在目录里保留扩展名，改标题时保留原扩展名；例如 `周报.txt` 改成“月报”得到 `月报.txt`。
- 直接打开未勾选格式的文件会自动启用它的格式族；PDF/DOCX 等二进制文档不会被误当文本打开。
- 纯文本/日志用原生等宽预览；数据/代码用等宽代码预览；HTML 清理脚本与样式后只读渲染。

## 修复与打磨

- 全新配置的默认字号统一为 11pt，避免首次启动字号偏小。
- 最近打开列表也遵守格式过滤，不会出现目录里已隐藏、最近打开却还能点的情况。
- 打开文件筛选器由格式表动态生成，覆盖全部支持的扩展名。

## 安装

1. 下载 `MarkNote-1.10.0-win64.zip` 并解压到任意目录。
2. 双击 `MarkNote.exe`（完整版，含 AI 桥接）；只需要编辑器时可用 `MarkNote-slim.exe`。
3. 首次启动默认库在 `文档\MarkNote`；可在 `文件 → 打开目录…` 换库。

## 验证

最终源码在 1.10.0 构建上重跑 **124/124** 项回归：

- 核心 43、布局 10、标题 12、视图 11、数据安全 13、目录树/分屏 18、文本格式 17。
- 完整版与精简版均 0 warning / 0 error。

## SHA-256

```text
1568F186DC0BE99F4725DB30585FBCCF267C802454F9AA82A0D9DC6157B6E201  MarkNote-1.10.0-win64.zip
```

设计与交付细节见 `docs/FEATURE-1.10-FORMATS.md`、`docs/STATUS-1.10.0.md`。
