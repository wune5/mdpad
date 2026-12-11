// TabBar.h - 顶部标签栏
//
// 自绘 tab 条（不用 Fl_Tabs：样式老、带不了关闭按钮）。每个 tab 显示
// 文档名 + 脏标记，当前 tab 高亮；交互：左键切换、点 × 关闭、中键关闭、
// 双击空白新建。风格对齐自绘的工具栏/侧栏（UiColors）。

#ifndef MDPAD_TAB_BAR_H
#define MDPAD_TAB_BAR_H

#include <FL/Fl_Group.H>

#include <functional>
#include <string>
#include <vector>

class TabBar : public Fl_Group {
 public:
  struct Item {
    std::string title;  ///< 已处理好的显示文本（不含脏标记）
    bool dirty = false; ///< 脏标记：末尾画 " *"，标题截断时也保留
  };

  TabBar(int X, int Y, int W, int H);

  /// 整体替换 tab 列表并设置当前项（current 越界表示无当前）
  void set_items(const std::vector<Item> &items, int current);
  int current() const { return current_; }
  int count() const { return int(items_.size()); }

  std::function<void(int)> on_switch;  ///< 点了第 idx 个 tab
  std::function<void(int)> on_close;   ///< 要关闭第 idx 个（× / 中键）
  std::function<void(int)> on_context; ///< 右键第 idx 个 tab（宿主弹上下文菜单）
  std::function<void()> on_new;        ///< 双击空白处新建

  void apply_theme(bool dark);

  int handle(int e) override;

 private:
  void draw() override;
  /// 屏幕坐标 -> tab 下标；-1 = 空白区
  int tab_at(int cx) const;
  /// tab idx 的关闭按钮左缘（相对 bar 的 x）；越界返回 INT_MAX（命中不了）
  int close_x(int idx) const;
  /// 第 idx 个 tab 的几何（相对 bar 的 x 起）；返回宽度
  int tab_rect(int idx, int &x0, int &x1) const;

  std::vector<Item> items_;
  int current_ = -1;
  int hover_ = -1;      ///< hover 的 tab；-1 无
  int hover_close_ = -1;
  bool dark_ = false;
};

#endif  // MDPAD_TAB_BAR_H
