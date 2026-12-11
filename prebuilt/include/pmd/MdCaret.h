// MdCaret.h - 光标移动规则
//
// 纯函数：只吃 Document / Layout，不碰控件。这样规则本身可以在没有窗口的
// 情况下测（--caret-test），也方便以后换成别的交互层。
//
// 光标位置用**可见坐标** MdPos：用户看到的是「第 5 个字」，不是「第 12 个字节」。
// 源码偏移是派生的，由 Document::pos_to_offset() 换算。
// 这一点很关键：`**bold**` 里两个 `*` 之间没有可见位置，如果用源码偏移做步进，
// 光标的右移会有两下「没动」，用户会以为卡住了。

#ifndef PMD_MD_CARET_H
#define PMD_MD_CARET_H

#include "MdDocument.h"
#include "MdLayout.h"
#include "MdPos.h"

namespace pmd {

/// 左右移动 delta 个可见字符。越过块尾会落到下一块开头，越过块首落到上一块末尾。
/// 已经在文档两端时原样返回。
MdPos caret_horizontal(const Document &doc, const MdPos &from, int delta);

/// 上下移动 lines 行（负数向上）。
/// goal_x 是「想要保持的列位置」（内容坐标），连续上下移动时传入同一个值才不会
/// 因为短行而漂移；传 -1 表示用当前位置的 x。
/// *moved 返回是否真的移动了（已经在首行/末行时为 false）。
MdPos caret_vertical(const Layout &lay, const MdPos &from, int goal_x, int lines,
                     bool *moved = nullptr);

/// 移到当前**可见行**的首（to_end=false）或尾。注意是软换行后的视觉行，
/// 不是 Markdown 的逻辑行。
MdPos caret_line_edge(const Layout &lay, const MdPos &from, bool to_end);

/// 文档首（to_end=false）或文档末。
MdPos caret_doc_edge(const Document &doc, bool to_end);

/// 左右按词移动（Ctrl+←/→）。dir > 0 向文档尾。
/// 规则与 Windows 一致：右侧若当前是词就吃完整个词，否则跳过空白标点到下一个词首；
/// 左侧先跳过空白标点，再吃完整个词。词按「拉丁字母数字」与「CJK」分成两类，
/// 所以 `中文abc` 会在中间断开，不会一次跳到底。可以跨块。
MdPos caret_word(const Document &doc, const MdPos &from, int dir);

/// 包含 pos 的「同一类字符」区间，双击选词用。空白、标点、词各自成段，
/// 所以双击空白选空白、双击标点选标点（和浏览器的行为一致）。
/// 不跨块：区间钳在当前块内。
MdRange word_range(const Document &doc, const MdPos &pos);

/// 包含 pos 的整个块，三击选段用。
MdRange block_range(const Document &doc, const MdPos &pos);

/// 表格单元格坐标。块内线性位置（单元格之间 `\t`、行之间 `\n`）换算成行列。
struct CellPos {
  int row = -1;
  int col = -1;
  int ch = 0;    ///< 单元格内可见字符偏移
  int start = 0; ///< 该单元格第一个字符在块内的线性偏移
  int len = 0;   ///< 该单元格的可见字符数
};

/// 把块内线性位置换算成单元格坐标。不是表格块、或表格没有单元格时返回 false。
/// 落在单元格末尾时归属**这一格**（光标在最后一格字之后，按 Tab 才去下一格）。
bool cell_at(const Document &doc, int block, int ch, CellPos *out);

/// 按格跳：dir > 0 下一格、< 0 上一格。跨行时到行首/上一行行尾。
/// 已经在首格/末格时原样返回。不是表格块时也原样返回（调用方自己判断要不要缩进）。
MdPos cell_step(const Document &doc, const MdPos &from, int dir);

/// 上下跳到相邻行的同一列（没有那一列时钳到该行最后一格）。
/// 用于表格里按上下/回车——在单元格里插回车会把表格拆坏。
MdPos cell_row_step(const Document &doc, const MdPos &from, int dir);

/// (row, col) 这一格在块内的线性起点。越界返回 -1。
/// 编辑操作（插行/删行之后把光标放回同列格）用它落点。
int cell_start(const Document &doc, int block, int row, int col);

}  // namespace pmd

#endif  // PMD_MD_CARET_H
