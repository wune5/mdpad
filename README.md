# mdpad

Windows 上的 Markdown 查看与编辑工具。Typora 那种「边写边看」的形态：正文直接显示排版结果，光标进到哪一段，那一段的源码标记（`**`、`# `、`` ` ``）才露出来。

## 用法

双击 `mdpad.exe` 直接开一个空文档，或者把 `.md` 文件拖到窗口里、拖到 exe 图标上。

| 操作 | 快捷键 |
|---|---|
| 打开 / 保存 / 另存为 / 新建 | `Ctrl+O` / `Ctrl+S` / `Ctrl+Shift+S` / `Ctrl+N` |
| 撤销 / 重做 | `Ctrl+Z` / `Ctrl+Y` |
| 查找 / 替换 | `Ctrl+F` / `Ctrl+H` |
| 粗体 / 斜体 / 行内码 / 链接 | `Ctrl+B` / `Ctrl+I` / ``Ctrl+` `` / `Ctrl+K` |
| 标题 1–6 / 正文 | `Ctrl+1` … `Ctrl+6` / `Ctrl+0` |
| 删除线 / 无序列表 / 有序列表 / 引用 | `Ctrl+Shift+X` / `Ctrl+Shift+U` / `Ctrl+Shift+O` / `Ctrl+Shift+Q` |
| 代码块 / 表格 / 分隔线 | `Ctrl+Shift+C` / `Ctrl+Shift+T` / `Ctrl+Shift+R` |
| 导出 HTML / 复制为 HTML | `Ctrl+Shift+E` / — |
| 源码模式（原文视图） | `Ctrl+/` |
| 源码标记 / 打字机滚动 / 侧栏 | `Ctrl+F10` / `Ctrl+F11` / `Ctrl+F9` |
| 放大 / 缩小 / 实际大小 | `Ctrl+=` / `Ctrl+-` / — |

图片：拖进来、粘贴，或者 `编辑 → 插入图片…`。图片会复制到文档旁边的 `images/` 目录，正文里写相对路径。

## 命令行

```
mdpad.exe [文件]            打开文件
mdpad.exe --console [文件]  附带一个控制台窗口看日志
mdpad.exe --help            列出全部参数
mdpad.exe --version         打印版本号
```

## 说明

- 系统要求：64 位 Windows 10 及以上。
- 文件编码保留原样：UTF-8 / GBK、CRLF / LF、有无 BOM，存回去都不变。
- 停手 2 秒会自动保存（仅限已经有文件名的文档），可在 `文件 → 自动保存` 关掉。
- 主题、字号、侧栏开关等设置记在 `%APPDATA%\mdpad` 下。

---

## English

A lightweight Markdown viewer and editor for Windows, in the spirit of Typora: the body text is rendered as you write, and the source markers (`**`, `# `, `` ` ``) only show up in the paragraph your cursor is in.

### Usage

Double-click `mdpad.exe` to start with a blank document, or drop a `.md` file onto the window or onto the exe icon.

| Action | Shortcut |
|---|---|
| Open / Save / Save As / New | `Ctrl+O` / `Ctrl+S` / `Ctrl+Shift+S` / `Ctrl+N` |
| Undo / Redo | `Ctrl+Z` / `Ctrl+Y` |
| Find / Replace | `Ctrl+F` / `Ctrl+H` |
| Bold / Italic / Inline code / Link | `Ctrl+B` / `Ctrl+I` / ``Ctrl+` `` / `Ctrl+K` |
| Heading 1–6 / Body text | `Ctrl+1` … `Ctrl+6` / `Ctrl+0` |
| Strikethrough / Bullet list / Numbered list / Quote | `Ctrl+Shift+X` / `Ctrl+Shift+U` / `Ctrl+Shift+O` / `Ctrl+Shift+Q` |
| Code block / Table / Horizontal rule | `Ctrl+Shift+C` / `Ctrl+Shift+T` / `Ctrl+Shift+R` |
| Export HTML / Copy as HTML | `Ctrl+Shift+E` / — |
| Source mode (raw view) | `Ctrl+/` |
| Source markers / Typewriter scrolling / Sidebar | `Ctrl+F10` / `Ctrl+F11` / `Ctrl+F9` |
| Zoom in / out / Actual size | `Ctrl+=` / `Ctrl+-` / — |

Images: drag them in, paste, or use `Edit → Insert Image…`. Images are copied to an `images/` folder next to the document and referenced with relative paths.

### Command line

```
mdpad.exe [file]            open a file
mdpad.exe --console [file]  attach a console window for logs
mdpad.exe --help            list all options
mdpad.exe --version         print version
```

### Notes

- Requires 64-bit Windows 10 or later.
- File encoding is preserved as-is: UTF-8 / GBK, CRLF / LF, with or without BOM — saving never changes it.
- Auto-saves 2 seconds after you stop typing (only for documents that already have a file name); can be turned off under `File → Auto Save`.
- Settings such as theme, font size and sidebar visibility are stored under `%APPDATA%\mdpad`.

