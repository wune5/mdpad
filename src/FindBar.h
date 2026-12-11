// FindBar.h - 查找/替换条
//
// 控件只负责「找出所有命中、把当前那个滚到可见」，没有搜索框，也不做替换——
// 那两件事在这里：一个输入框、一个计数、上下两个按钮、替换那一路。
//
// 替换走源码：命中位置在源码里是连续的 query 字节，长度就是 query 的字节数
// （大小写折叠只影响 ASCII，不改变长度）。

#ifndef MDPAD_FIND_BAR_H
#define MDPAD_FIND_BAR_H

#include <FL/Fl_Group.H>

#include <functional>
#include <string>

class Fl_Box;
class Fl_Button;
class Fl_Input;
class Fl_Toggle_Button;

namespace pmd {
class MdView;
}

/// 在整篇源码里替换所有命中。ci = 只折叠 ASCII 大小写（和控件查找的规则一致）。
/// 抽成纯函数是为了能脱离控件测：替换全部只走一次 replace_range，一条撤销记录。
/// *count 返回替换了多少处。
std::string mdpad_replace_all(const std::string &src, const std::string &query,
                              const std::string &rep, bool ci, int *count);

class FindBar : public Fl_Group {
 public:
  FindBar(int X, int Y, int W, int H, pmd::MdView *view);

  void set_replace_mode(bool on);
  bool replace_mode() const { return replace_; }
  /// 当前模式需要的高度（替换模式多一行）
  int preferred_height() const { return replace_ ? 70 : 36; }

  void focus_find();
  void refind();
  /// 多 tab：切到另一个文档时把搜索目标换过去（清空上次的命中态）
  void set_view(pmd::MdView *v);
  /// 预填查询/替换串并立刻搜一次（启动参数与自检用）
  void set_query(const char *q, const char *r);
  void apply_theme(bool dark);

  // 替换动作做成 public 是给自检直调的：按键没法无人值守模拟，
  // 只能像真实回调那样直接调这两个入口验证端到端行为。
  void do_replace_one();
  void do_replace_all();

  std::function<void()> on_close;  ///< 用户按 Esc / 点关闭

  int handle(int e) override;

 private:
  void do_find();
  void update_count();

  static void cb_find(Fl_Widget *, void *);
  static void cb_next(Fl_Widget *, void *);
  static void cb_prev(Fl_Widget *, void *);
  static void cb_case(Fl_Widget *, void *);
  static void cb_close(Fl_Widget *, void *);
  static void cb_replace(Fl_Widget *, void *);
  static void cb_replace_all(Fl_Widget *, void *);

  pmd::MdView *view_ = nullptr;

  Fl_Input *find_in_ = nullptr;
  Fl_Input *repl_in_ = nullptr;
  Fl_Box *count_ = nullptr;
  Fl_Button *prev_ = nullptr;
  Fl_Button *next_ = nullptr;
  Fl_Toggle_Button *case_ = nullptr;
  Fl_Button *close_ = nullptr;
  Fl_Button *repl_btn_ = nullptr;
  Fl_Button *repl_all_btn_ = nullptr;

  bool replace_ = false;
  bool dark_ = false;
};

#endif  // MDPAD_FIND_BAR_H
