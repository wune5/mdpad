// MdParser.h - Markdown 解析入口（基于 md4c）

#ifndef PMD_MD_PARSER_H
#define PMD_MD_PARSER_H

#include <cstddef>
#include <string>

#include "MdDocument.h"

namespace pmd {

/// 解析开关。默认值就是预览器想要的那一套（GFM 表格/删除线/任务列表）。
struct ParseOptions {
  bool tables = true;
  bool strikethrough = true;
  bool tasklists = true;
  bool autolinks = true;
  bool footnotes = true;   ///< [^label] 脚注（引用上标 + 文末定义）
  bool supsub = true;      ///< ^上标^ 与 ~下标~
  bool emoji = true;       ///< :name: 短代码替换成 emoji 字符
  bool hard_soft_breaks = false;  ///< 把每个软换行都当成硬换行

  /// 把空行也解析成块（Block::ghost）。编辑时必须打开：没有它，两段之间的空白
  /// 区点不进去，光标会被吸到相邻段落上。只读时不打开，渲染完全不受影响。
  bool blank_lines = false;

  /// 给空文档补一个幽灵段落，否则一个字都打不进去。
  /// 只跟 blank_lines 配合使用（空文档没有任何空行可报）。
  bool empty_doc_placeholder = false;

  /// 源码模式：完全不解析 Markdown，把 source 按 '\n' 切成「一行一个段落块」，
  /// 每块的文本就是该行原文（`# `、`**` 这些标记原样保留）。
  ///
  /// 这样做而不是另画一层文本，是为了让光标、选区、编辑、撤销、查找、输入法
  /// 全都沿用同一套「块 + 字符偏移」的换算——它们在源码模式下照样成立。
  bool plain_lines = false;
};

/// 用 doc->source 重新解析，结果写回 *doc。
/// **源码原地保留、不复制** —— 流式追加和编辑都走这里：改完 source 调一次即可。
void reparse(Document *doc, const ParseOptions &opt = ParseOptions());

/// 只解析 source[begin, end)，块**追加**到 out。
///
/// 因为 Ctx::base 指向整篇 source 的开头（不是 begin），回调里 `text - base`
/// 算出来就是绝对字节偏移，所以 out 里的 Span::src_off 不用再做平移。这是
/// 增量重解析（MdIncremental）能成立的前提。
///
/// 只做解析，**不回填块的源码区间**（那一步依赖行索引，见 resolve_block_ranges_range）。
/// 也不清空 out：调用方负责准备好一个空数组。
///
/// 前提：begin 必须是「解析器状态为空」的行首——没有任何打开的容器、叶块或围栏。
/// 否则片段解析和整篇解析会得出不同结果。怎么保证这一点见 MdIncremental。
void parse_range(Document *doc, std::vector<Block> *out, std::size_t begin, std::size_t end,
                 const ParseOptions &opt);

/// 检测文档开头的 YAML front matter（首行 `---` 到下一个 `---` / `...`）。
/// 返回闭合行行尾（含换行）之后的偏移；没有 front matter 返回 0。
int front_matter_end(const std::string &src);

/// 解析一段文本。会把文本拷进 Document::source，再调 reparse()。
Document parse_markdown(const char *utf8, std::size_t len,
                        const ParseOptions &opt = ParseOptions());
Document parse_markdown(const std::string &utf8, const ParseOptions &opt = ParseOptions());

}  // namespace pmd

#endif  // PMD_MD_PARSER_H
