// MdHtml.h - 把排版结果序列化成 HTML
//
// 为什么不用 md4c 自带的 md4c-html：那个后端要额外一份 md4c-html.c，而且它走的是
// 解析器的原始回调，和控件真正画出来的东西是两条路。这里直接从 Document 序列化，
// 导出的 HTML 与本机看到的排版天然一致（粗体就是粗体、表格就是表格、任务列表就是
// 复选框），不会出现「编辑器里是一个样、导出是另一个样」。
//
// 只产出**片段**：<html>/<head>/<style> 属于宿主的版式，不该由控件决定。

#ifndef PMD_MD_HTML_H
#define PMD_MD_HTML_H

#include <string>

#include "MdDocument.h"

namespace pmd {

struct HtmlOptions {
  /// 软换行输出 <br>。控件里换行就是换行，为了跟屏幕一致，默认打。
  bool hard_breaks = true;
  /// 任务列表画成 <input type="checkbox" disabled>
  bool task_checkboxes = true;
  /// 代码块带 class="language-xxx"，方便宿主套高亮
  bool code_language_class = true;
};

/// 序列化一份解析结果。ghost（空行占位块）会被跳过。
std::string render_html(const Document &doc, const HtmlOptions &opt = HtmlOptions());

/// 解析 + 序列化。
std::string markdown_to_html(const std::string &markdown, const HtmlOptions &opt = HtmlOptions());

}  // namespace pmd

#endif  // PMD_MD_HTML_H
