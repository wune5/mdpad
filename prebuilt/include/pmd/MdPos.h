// MdPos.h - 文档位置
//
// 位置用「块下标 + 块内字符偏移」表示，而不是源码字节偏移。
// 原因：行内标记（`**`、`` ` ``、`[text](url)`）在渲染后已经不存在，
// 用户看到的是「第 5 个字」，不是「第 12 个字节」。选区和点击都基于可见内容，
// 所以内部位置必须跟着可见内容走。
//
// 与源码字节偏移的换算是 Document::pos_to_offset() / offset_to_pos()。
// 编辑功能拿到源码偏移后才能改 `Document::source`。

#ifndef PMD_MD_POS_H
#define PMD_MD_POS_H

namespace pmd {

/// 文档内的一个位置。
struct MdPos {
  int block = -1;  ///< doc.blocks 下标；-1 表示无效
  int ch = 0;      ///< 块内**可见字符**偏移（不是字节）

  MdPos() {}
  MdPos(int b, int c) : block(b), ch(c) {}

  bool valid() const { return block >= 0; }

  bool operator==(const MdPos &o) const { return block == o.block && ch == o.ch; }
  bool operator!=(const MdPos &o) const { return !(*this == o); }
};

/// 半开区间 [start, end)。选区排序后用它表达，避免到处成对传 4 个 int。
struct MdRange {
  MdPos start;
  MdPos end;

  bool empty() const { return start == end; }
};

/// 前后顺序比较（块优先，再比块内字符）。
inline bool pos_less(const MdPos &a, const MdPos &b) {
  return (a.block < b.block) || (a.block == b.block && a.ch < b.ch);
}

}  // namespace pmd

#endif  // PMD_MD_POS_H
