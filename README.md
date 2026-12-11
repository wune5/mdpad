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
- 目录里的 `msvcp140.dll`、`vcruntime140*.dll` 这些是 Visual C++ 运行时，本机没装也能跑就靠它们，不要删。
