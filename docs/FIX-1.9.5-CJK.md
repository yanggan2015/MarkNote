# MarkNote 1.9.5：修复纯文本预览的中文方框

## 现象

“纯文本”视图里中文全部变成空心方框，标题、路径、目录树正常，表格的 `|`、`-`、数字和英文仍可见。用户截图中的文档是中文长文，编辑区和渲染区尚未看到同样问题。

## 根因

“纯文本”视图不是 WebView2，而是原生 RichEdit。`md.c` 给所有非代码文本设置同一个 `CHARFORMAT2W`：

```c
cf->szFaceName = L"Segoe UI";
```

`Segoe UI` 本身不含中文字形，依赖 RichEdit 的字体回退链。部分 Windows 环境（不同 RichEdit 版本、DPI、字体链接配置）不会对 `CHARFORMAT` 指定的 face 做回退，于是中文被画成缺字方框；标题/目录用的是 GDI 控件，回退正常，所以只有正文出问题。

## 修复

1. `md_is_cjk_bmp()` 判断 BMP 内的 CJK 标点、假名、汉字、谚文、全角字符。
2. `md_cjk_span()` 对代理对按码点判断：CJK 扩展区（U+20000–U+2FA1F）才使用中文字体，emoji 不会被误判成汉字。
3. RichEdit 的样式 run 再按“是否 CJK”切分：
   - 中文/日文/韩文 → `Microsoft YaHei UI`
   - 普通拉丁文 → `Segoe UI`
   - 纯 ASCII 代码 → `Consolas`
   - 代码块里的中文 → `Microsoft YaHei UI`，英文仍是 `Consolas`
4. `CHARFORMAT2W` 同时设置 `CFM_CHARSET` 和 `DEFAULT_CHARSET`，避免字符集被固定成 ANSI。
5. 引用前的 `│` 拆成独立 `ST_QUOTEBAR` 样式，不再被引用文本的斜体带歪；中文标点 `U+3000–U+303F` 也纳入 CJK 字体范围。

这样中文不依赖 RichEdit 的隐式回退，英文和代码仍保持原来的字体气质。

## 边界

- 这次只改预览的字体选择，不改 Markdown 源文本、编码和保存逻辑。
- 如果同一篇笔记在“编辑”视图里也显示方框，说明问题在文件编码而不是预览字体；需要拿到原文件确认（当前支持 UTF-8 / UTF-8 BOM / UTF-16LE BOM / GBK）。
- `Microsoft YaHei UI` 是 Windows 10/11 中文环境的系统字体；如果目标机器没有该字体，需要再增加字体探测/回退。

## 验证

- 中文标题、普通正文、引用、代码块中文、表格源码均能显示。
- 纯文本视图截图：`build\ui195-cjk-final.png`
- 完整回归在 1.9.5 最终源码上重跑 107/107，结果见 `docs\STATUS-1.9.5.md`。
