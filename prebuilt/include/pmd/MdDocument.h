// MdDocument.h - 文档模型
//
// 设计：不做完整 AST，只保留「排版所需的扁平块列表」。
// 每个块内部的行内内容是一串 Span，Span 携带样式位掩码与链接地址。
// 这个模型的唯一目的是让 MdLayout 能一次顺序遍历出可视行。
//
// 位置有两套坐标，别混：
//   * 可见坐标：块下标 + 块内**可见字符**偏移（MdPos）。选区和点击用它。
//   * 源码坐标：Document::source 里的字节偏移。改动文本、读写文件用它。
// 两者的换算是 pos_to_offset() / offset_to_pos()。

#ifndef PMD_MD_DOCUMENT_H
#define PMD_MD_DOCUMENT_H

#include <string>
#include <utility>
#include <vector>

#include "MdPos.h"

namespace pmd {

/// 行内样式位掩码。多个样式可以叠加（粗体 + 行内码 + 链接）。
enum InlineStyle : unsigned {
  STYLE_NONE = 0u,
  STYLE_BOLD = 1u << 0,
  STYLE_ITALIC = 1u << 1,
  STYLE_CODE = 1u << 2,
  STYLE_STRIKE = 1u << 3,
  STYLE_LINK = 1u << 4,
  STYLE_UNDERLINE = 1u << 5,
  STYLE_DIM = 1u << 6,   ///< 原始 HTML、脚注标记等弱化内容
  STYLE_MARK = 1u << 7,  ///< ==高亮==
  STYLE_IMAGE = 1u << 8, ///< 图片（text 里存的是 alt）
  // 代码块着色（只在代码块的 run 上出现，见 MdHighlight）
  STYLE_HL_KW = 1u << 9,   ///< 关键字
  STYLE_HL_STR = 1u << 10, ///< 字符串
  STYLE_HL_CMT = 1u << 11, ///< 注释
  STYLE_HL_NUM = 1u << 12, ///< 数字
  STYLE_HL_FN = 1u << 13,  ///< 函数名（标识符后跟 "("）
  STYLE_HL_PROP = 1u << 14, ///< 属性（"." 之后的标识符）
  STYLE_SUP = 1u << 15,   ///< 上标 ^x^、脚注引用
  STYLE_SUB = 1u << 16,   ///< 下标 ~x~
  STYLE_EMOJI = 1u << 17  ///< emoji 短代码替换出来的字符(绘制时换 emoji 字体)
};

enum class Align { Left, Center, Right };

/// 一段样式一致的行内文本。
struct Span {
  std::string text;        ///< UTF-8 渲染后的文本（不含 Markdown 标记）
  unsigned style = STYLE_NONE;
  std::string href;        ///< 仅链接非空
  std::string src;         ///< 仅图片非空，图片地址

  // --- 与源码的对应关系（编辑用；只读渲染完全不依赖这三个字段）
  /// 在 Document::source 中的字节偏移；-1 表示这段文本不对应源码的任何位置
  /// （例如软换行、HTML 实体解码出来的内容）。
  int src_off = -1;
  /// 对应源码的字节数。注意不一定等于 text.size()：HTML 实体 `&amp;` 是 5 字节源码
  /// 解码成 1 字节文本。
  int src_len = 0;
  /// text 与 source[src_off, src_off+src_len) 是否逐字节相同。
  /// 为 false 时只能把整段映射到 src_off，无法逐字符精确定位。
  bool src_exact = false;

  /// text 的可见字符数（不是字节数）。惰性缓存：-1 表示还没算过，第一次
  /// char_count() 时现算并记住。位置换算每秒要问几千次，别每次现算。
  /// 注意：读过一次之后就不能再改 text 了，否则缓存会过期（解析器只在收尾前追加）。
  mutable int char_len = -1;

  /// 本段的可见字符数。
  int char_count() const;
};

struct TableCell {
  std::vector<Span> spans;
  bool header = false;
  Align align = Align::Left;
};

struct TableRow {
  std::vector<TableCell> cells;
};

enum class BlockKind { Paragraph, Heading, Code, Quote, ListItem, Rule, Table };

/// 一个块。标题/列表/引用/代码块都复用这一个结构，靠 kind 与几个字段区分。
struct Block {
  BlockKind kind = BlockKind::Paragraph;
  int level = 0;        ///< 标题级别 1..6
  int indent = 0;       ///< 列表嵌套深度（0 起）
  int quote_depth = 0;  ///< 引用嵌套深度
  bool ordered = false;
  bool task = false;
  bool checked = false;
  std::string marker;           ///< 列表符号，如 "•" / "3." / "[x]"
  std::string info;             ///< 代码块语言
  std::vector<Span> spans;
  std::vector<TableRow> rows;   ///< 仅 Table
  int columns = 0;              ///< 仅 Table

  // --- 在源码中的区间（编辑用；渲染不依赖）
  /// 块覆盖的源码字节区间 [src_begin, src_end)，含 Markdown 标记（`# `、`- `、
  /// 代码围栏行也计入）。由 resolve_block_ranges() 回填，-1 表示未知。
  int src_begin = -1;
  int src_end = -1;

  /// 幽灵段落：空行上的占位块，没有文本。
  /// Markdown 里空行不是块，但光标得有个地方站——没有它，空文档打不了字，
  /// 两段之间的空白点不进去。只在可编辑状态下由解析器产生（见 ParseOptions），
  /// 只读渲染完全不受影响。
  ///
  /// 每个幽灵段落代表**一行**空行：连续三个空行会产生三个块，这样每一行都能
  /// 单独放光标。src_begin/src_end 就是那一行空行的源码区间。
  bool ghost = false;

  bool has_src_range() const { return src_begin >= 0 && src_end >= src_begin; }
};

/// 一份解析结果。source 与 blocks 始终一致（由 reparse() 保证）。
struct Document {
  /// 原始 Markdown（UTF-8）。保留它是为了位置映射，以及给编辑功能提供改动基准。
  std::string source;
  std::vector<Block> blocks;

  /// 每行的起始字节偏移，升序。由 build_line_index() 维护，reparse() 会调。
  /// 行数 = 换行符数 + 1：以 '\n' 结尾的文件末尾有一个空行（编辑器常态）。
  /// 不变量：永远至少有一行（空文档算 1 个空行），这样 line_count() 不会为 0。
  std::vector<int> line_offsets{0};

  bool empty() const { return blocks.empty(); }
  void clear();

  // ---------------------------------------------------------------- 行索引
  /// 按当前 source 重建行索引。直接改了 source 之后、用行相关接口之前要调。
  void build_line_index();
  int line_count() const { return int(line_offsets.size()); }
  /// 第 line 行的起始偏移（钳到有效行）。
  int line_begin(int line) const;
  /// 第 line 行的结束偏移，不含行尾的 \r\n（钳到有效行）。
  int line_end(int line) const;
  /// 字节偏移所在的行号。off 钳到 [0, source.size()]。
  int line_of_offset(int off) const;
  int line_begin_at(int off) const { return line_begin(line_of_offset(off)); }
  int line_end_at(int off) const { return line_end(line_of_offset(off)); }

  /// 块内可见字符数。表格按「单元格 \t 分隔、行 \n 分隔」摊平后计数。
  int block_char_count(int block) const;

  /// 块内第 ch 个可见字符的码位（表格分隔符返回 '\t' / '\n'）。
  /// ch 越界或块非法返回 0。词移动、双击选词靠它做字符分类。
  unsigned block_codepoint(int block, int ch) const;

  /// 覆盖 offset 的块；找不到返回 -1。块区间由 resolve_block_ranges() 回填，
  /// 还没回填时退化成用片段扫描（慢，但正确）。
  int block_at_offset(int offset) const;

  /// 可见位置 -> 源码字节偏移。返回 -1 表示该处没有对应的源码位置
  /// （表格的列/行分隔符、软换行、块尾之后）。ch 越界会被钳到块尾。
  int pos_to_offset(int block, int ch) const;

  /// 源码字节偏移 -> 可见位置。落在不可映射的文本上时，退化为该段文本的起点。
  /// 返回 false 表示这个偏移在任何块里都没有可见位置（Markdown 标记、空行）。
  bool offset_to_pos(int offset, int *block, int *ch) const;

  /// 已知落在 block 内时，源码偏移 -> 块内可见字符偏移。-1 表示这块里映射不出来。
  /// 不找块、不跨块，纯块内换算。
  int ch_in_block(int block, int offset) const;

  /// offset_to_pos 的宽松版：找不到精确位置时退到最近的可显示位置，
  /// 保证光标不会「消失」。编辑时用这个。
  /// prefer_after 为 true 时优先往后找（用于块起点），否则往前。
  bool offset_to_pos_clamped(int offset, int *block, int *ch, bool prefer_after = false) const;
};

/// 回填每个块的源码区间 [src_begin, src_end)。reparse() 末尾自动调用。
/// 块区间靠 span 的源码偏移 + 行边界推导：含块级标记，代码块含围栏行。
void resolve_block_ranges(Document *doc);

/// 只回填块 [first, last) 的区间，last_end 是「上一块的末尾」（首块传 0）。
/// 增量重解析拼完块之后用它，避免整篇重扫。
void resolve_block_ranges_range(Document *doc, int first, int last, int last_end);

/// GFM 表格一条源码行切成格子：每格 [start,end) 字节区间（行内坐标，不含
/// 分隔 |）。`\|` 是转义竖线不算分隔；行内代码里的 | 也不算（反引号开关
/// 近似）。表格编辑（增删行列）与空单元格补位都靠它。
std::vector<std::pair<int, int>> split_table_row(const std::string &line);

/// 给 [first,last) 区间内表格块的空单元格补一个空白占位 span。
/// 空格 cell 没有任何 span 时在摊平模型里是不可映射的盲区：插行/插列后
/// 光标放不进新格，点击、Tab 进空格也会被钳到别的格。补上之后每格都有
/// 可映射内容（text=" " 指向格内空白区，格区间为空时 src_exact=false）。
/// 必须在 resolve_block_ranges() 之后调（依赖块的 src 区间）。
void fill_empty_table_cells(Document *doc, int first, int last);

/// 把一个块的内容摊平成纯文本，用于复制与位置计算。
/// 表格按「单元格以 \t 分隔、行以 \n 分隔」摊平。
std::string block_plain_text(const Block &block);

}  // namespace pmd

#endif  // PMD_MD_DOCUMENT_H
