// Sidebar.h - 左栏（当前只有大纲）
//
// 标题树是从 Document 的块列表里现抽的，不额外维护索引：
// 每次重排后 rebuild 一次，几十上百个标题的开销可以忽略。

#ifndef MDPAD_SIDEBAR_H
#define MDPAD_SIDEBAR_H

#include <FL/Fl_Group.H>

#include <functional>
#include <string>
#include <vector>

#include "pmd/MdDocument.h"

class Fl_Box;
class Fl_Browser;
class OutlineBrowser;

class Sidebar : public Fl_Group {
 public:
  Sidebar(int X, int Y, int W, int H);

  /// 按当前文档重建标题树
  void rebuild(const pmd::Document &doc);
  /// 源码模式：直接扫原文的行首 `#` 抽标题。行号就是块下标，跳转逻辑不变。
  void rebuild_from_source(const std::string &src);
  /// 高亮「视野顶部所在的这一节」：传视野顶部块下标。
  /// 只挪高亮，不触发 on_pick——它是被动跟随，不该反过来滚动正文。
  void set_active_block(int block);
  /// block 是不是大纲里的某一项。宿主用它判断「光标正停在标题上」。
  bool contains_block(int block) const;
  /// 当前高亮项对应的块下标；没有高亮项返回 -1。
  int active_block() const;
  /// 自检用：第 row 行（1-based）中心的屏幕坐标与对应块下标。
  /// 点击注入后要靠它反查「实际点中了哪一项」。
  bool dev_row_info(int row, int *block, int *sx, int *sy) const;
  /// 自检用：列表当前选中行（Fl_Browser::value()，1-based；0=无）
  int dev_value_row() const;
  void apply_theme(bool dark);

  /// 点了某条大纲：参数是块下标
  std::function<void(int)> on_pick;

 private:
  void draw() override;
  /// 加一条大纲项（含按层级缩进与超宽省略）
  void add_entry(const std::string &text, int level, int block);

  Fl_Box *title_ = nullptr;
  OutlineBrowser *list_ = nullptr;
  std::vector<int> blocks_;  ///< 列表第 n 行 -> 块下标
  bool dark_ = false;
};

#endif  // MDPAD_SIDEBAR_H
