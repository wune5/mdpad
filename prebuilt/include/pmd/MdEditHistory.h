// MdEditHistory.h - 源码的撤销/重做栈
//
// 只管一个 std::string，不碰 Document / Layout / 控件，所以能脱离窗口测。
// MdView 负责「改完文本之后重新解析、重排、放光标」。
//
// 记录的是**最小改动**而不是快照：每次编辑存「从 offset 起删掉 X、插入了 Y」，
// 撤销就反向重放。这样 1 MB 文档打一万个字，栈里也只有一万条小记录，
// 而不是一万份 1 MB 快照。
//
// 连续输入会合并成一条（undo 时一次删掉整段），合并的判定交给调用方：
// 时间窗口、光标是否移动过，这些只有控件知道。

#ifndef PMD_MD_EDIT_HISTORY_H
#define PMD_MD_EDIT_HISTORY_H

#include <string>
#include <vector>

namespace pmd {

/// 一次最小改动：从 offset 起删掉 removed、插入 inserted。
struct EditOp {
  int offset = 0;
  std::string removed;   ///< 被删掉的原文本
  std::string inserted;  ///< 插入的新文本
};

class EditHistory {
 public:
  /// 清空历史。换文档时调。
  void reset();

  /// 执行一次编辑并记录。text 必须非空。
  /// merge 为 true 时，如果这次改动紧接在上一条之后（同向、位置衔接），
  /// 会并进上一条记录，撤销时一起回退。
  void apply(std::string *text, int offset, int remove_len, const std::string &insert,
             bool merge);

  /// 撤销 / 重做一次。*caret 返回改动之后光标应落的位置（源码偏移）。
  /// 没有可撤销/重做的时候返回 false，且不动 text。
  bool undo(std::string *text, int *caret);
  bool redo(std::string *text, int *caret);

  bool can_undo() const { return pos_ > 0; }
  bool can_redo() const { return pos_ < int(ops_.size()); }
  /// 撤销栈里有多少条（合并之后）
  int depth() const { return pos_; }
  int redo_depth() const { return int(ops_.size()) - pos_; }

 private:
  std::vector<EditOp> ops_;
  int pos_ = 0;  ///< 已执行的条数；ops_[pos_..] 是重做分支
};

}  // namespace pmd

#endif  // PMD_MD_EDIT_HISTORY_H
