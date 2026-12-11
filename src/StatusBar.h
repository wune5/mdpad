// StatusBar.h - 底部状态栏

#ifndef MDPAD_STATUSBAR_H
#define MDPAD_STATUSBAR_H

#include <FL/Fl_Group.H>

#include <string>

class Fl_Box;
class Fl_Button;
class Fl_Input_Choice;
class Fl_Toggle_Button;

class StatusBar : public Fl_Group {
 public:
  StatusBar(int X, int Y, int W, int H);

  void set_left(const std::string &s);
  void set_right(const std::string &s);
  /// 缩放百分比显示（用户正在输入时不打扰）
  void set_zoom_pct(int pct);
  /// 注入缩放动作：回调的 user_data 是构造时注入的 app 指针，
  /// 目标百分比用 zoom_pct() 取（zoom_fwd 解析后存好）
  void zoom_callback(Fl_Callback *cb, void *user);
  /// 最近一次点选/输入解析出的目标百分比
  int zoom_pct() const { return last_pct_; }
  /// 左下角两个视图切换按钮：注入动作（user_data = 宿主指针）
  void outline_callback(Fl_Callback *cb, void *user);
  void source_callback(Fl_Callback *cb, void *user);
  /// 同步按钮按下态（菜单/快捷键切换后也要更新）
  void set_outline_on(bool on);
  void set_source_on(bool on);
  /// 自检用：模拟在下拉里点选了一个百分比（走和真点击完全相同的回调链）
  void dev_trigger_zoom(int preset_pct);
  void apply_theme(bool dark);
  /// 子控件坐标是构造时按当时宽度算死的，得自己跟着重摆（AppWindow 直接调 resize）
  void resize(int X, int Y, int W, int H) override;

 private:
  void draw() override;
  static void zoom_fwd(Fl_Widget *w, void *);
  static void outline_fwd(Fl_Widget *w, void *);
  static void source_fwd(Fl_Widget *w, void *);
  void sync_toggle_colors();

  Fl_Toggle_Button *btn_outline_ = nullptr;  ///< 左下角：显示/隐藏大纲
  Fl_Toggle_Button *btn_source_ = nullptr;   ///< 左下角：源码模式
  Fl_Box *left_ = nullptr;
  Fl_Box *right_ = nullptr;
  Fl_Input_Choice *zoom_ = nullptr;  ///< 缩放下拉（可编辑），最右
  Fl_Callback *zoom_cb_ = nullptr;
  void *zoom_user_ = nullptr;
  int last_pct_ = 100;
  Fl_Callback *outline_cb_ = nullptr;
  void *outline_user_ = nullptr;
  Fl_Callback *source_cb_ = nullptr;
  void *source_user_ = nullptr;
  bool dark_ = false;
};

#endif  // MDPAD_STATUSBAR_H
