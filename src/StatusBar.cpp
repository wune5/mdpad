#include "StatusBar.h"

#include <FL/Fl_Box.H>
#include <FL/Fl_Input_Choice.H>
#include <FL/Fl_Toggle_Button.H>
#include <FL/fl_draw.H>

#include "AppTheme.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

/// 全部可选档位：每一档对应 1pt 字号（15pt = 100%），跟 Ctrl+= / Ctrl+- 的步进一致
const int kZoomPresets[] = {67,  73,  80,  87,  93,  100, 107, 113, 120,
                            127, 133, 140, 147, 153, 160, 167, 173};

/// 把用户输入的百分比钳到最近的可渲染档位；解析不出返回 false
bool parse_zoom_pct(const char *text, int *pct_out) {
  if (!text) return false;
  while (*text == ' ') ++text;
  char *end = nullptr;
  const long v = std::strtol(text, &end, 10);
  if (end == text || v < 30 || v > 400) return false;
  // 百分比 → 字号 pt（基准字号 = 100%）→ 钳到 10..26 → 再换回百分比
  int pt = int(v * mdpad::kBaseFontSize / 100.0 + 0.5);
  pt = pt < 10 ? 10 : (pt > 26 ? 26 : pt);
  *pct_out = int(pt * 100.0 / float(mdpad::kBaseFontSize) + 0.5);
  return true;
}

}  // namespace

StatusBar::StatusBar(int X, int Y, int W, int H) : Fl_Group(X, Y, W, H) {
  box(FL_FLAT_BOX);

  // 左下角两个视图切换按钮（图标来自用户参考图：○ 大纲、</> 源码）
  btn_outline_ = new Fl_Toggle_Button(X + 6, Y + 2, 24, H - 4, "○");
  btn_outline_->box(FL_FLAT_BOX);
  btn_outline_->down_box(FL_FLAT_BOX);
  btn_outline_->labelsize(13);
  btn_outline_->clear_visible_focus();
  btn_outline_->user_data(this);
  btn_outline_->callback(outline_fwd);
  btn_outline_->tooltip("显示/隐藏大纲 (F9)");

  btn_source_ = new Fl_Toggle_Button(X + 32, Y + 2, 24, H - 4, "</>");
  btn_source_->box(FL_FLAT_BOX);
  btn_source_->down_box(FL_FLAT_BOX);
  btn_source_->labelsize(11);
  btn_source_->clear_visible_focus();
  btn_source_->user_data(this);
  btn_source_->callback(source_fwd);
  btn_source_->tooltip("源码模式 (Ctrl+/)");

  left_ = new Fl_Box(X + 58, Y, W / 2, H);
  left_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  left_->labelsize(12);
  left_->labelfont(FL_HELVETICA);
  left_->box(FL_NO_BOX);

  right_ = new Fl_Box(X + W / 2, Y, W / 2 - 12, H);
  right_->align(FL_ALIGN_RIGHT | FL_ALIGN_INSIDE);
  right_->labelsize(12);
  right_->labelfont(FL_HELVETICA);
  right_->box(FL_NO_BOX);

  // 缩放下拉：点箭头选预设档，也可以直接敲百分比回车
  zoom_ = new Fl_Input_Choice(X + W - 104, Y + 2, 92, H - 4);
  zoom_->box(FL_FLAT_BOX);
  zoom_->textsize(12);
  zoom_->labelfont(FL_HELVETICA);
  zoom_->input()->textsize(12);
  zoom_->input()->callback(zoom_fwd);
  zoom_->input()->when(FL_WHEN_ENTER_KEY | FL_WHEN_NOT_CHANGED);
  for (int p : kZoomPresets) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%d%%", p);
    zoom_->add(buf);
  }
  zoom_->value("100%");
  zoom_->user_data(this);         // zoom_fwd 借 user_data 找回 StatusBar
  zoom_->input()->user_data(this);
  zoom_->callback(zoom_fwd);

  end();
  resizable(nullptr);
  apply_theme(false);
}

void StatusBar::set_left(const std::string &s) {
  if (left_->label() && s == left_->label()) return;
  left_->copy_label(s.c_str());
}

void StatusBar::set_right(const std::string &s) {
  if (right_->label() && s == right_->label()) return;
  right_->copy_label(s.c_str());
}

void StatusBar::set_zoom_pct(int pct) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%d%%", pct);
  // 用户正敲字的时候别把输入框抢走，等他回车/离开再说
  if (Fl::focus() == zoom_->input()) return;
  if (strcmp(zoom_->value(), buf) == 0) return;
  zoom_->value(buf);
  zoom_->update_menubutton();
}

void StatusBar::zoom_callback(Fl_Callback *cb, void *user) {
  zoom_cb_ = cb;
  zoom_user_ = user;
}

void StatusBar::outline_callback(Fl_Callback *cb, void *user) {
  outline_cb_ = cb;
  outline_user_ = user;
}

void StatusBar::source_callback(Fl_Callback *cb, void *user) {
  source_cb_ = cb;
  source_user_ = user;
}

void StatusBar::set_outline_on(bool on) {
  if (btn_outline_->value() == on) return;
  btn_outline_->value(on);
  sync_toggle_colors();
}

void StatusBar::set_source_on(bool on) {
  if (btn_source_->value() == on) return;
  btn_source_->value(on);
  sync_toggle_colors();
}

void StatusBar::sync_toggle_colors() {
  const mdpad::UiColors c = mdpad::ui_colors(dark_);
  // 按下 = 该视图正在显示：图标点亮；抬起 = 隐藏：灰掉
  btn_outline_->labelcolor(btn_outline_->value() ? c.text : c.muted);
  btn_source_->labelcolor(btn_source_->value() ? c.text : c.muted);
  redraw();
}

void StatusBar::zoom_fwd(Fl_Widget *w, void *) {
  // 回调源可能是下拉本身，也可能是它里面的输入框；构造时都把 this 塞进了 user_data
  StatusBar *self = static_cast<StatusBar *>(w->user_data());
  if (!self || !self->zoom_cb_) return;
  int pct = 0;
  if (!parse_zoom_pct(self->zoom_->value(), &pct)) return;
  self->last_pct_ = pct;
  self->zoom_cb_(w, self->zoom_user_);
}

void StatusBar::outline_fwd(Fl_Widget *w, void *) {
  StatusBar *self = static_cast<StatusBar *>(w->user_data());
  if (self && self->outline_cb_) self->outline_cb_(w, self->outline_user_);
}

void StatusBar::source_fwd(Fl_Widget *w, void *) {
  StatusBar *self = static_cast<StatusBar *>(w->user_data());
  if (self && self->source_cb_) self->source_cb_(w, self->source_user_);
}

void StatusBar::dev_trigger_zoom(int preset_pct) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%d%%", preset_pct);
  zoom_->value(buf);
  std::fprintf(stderr, "[zoom-pick] trigger %s\n", buf);
  std::fflush(stderr);
  zoom_fwd(zoom_, nullptr);
  std::fprintf(stderr, "[zoom-pick] callback returned\n");
  std::fflush(stderr);
}

void StatusBar::apply_theme(bool dark) {
  dark_ = dark;
  const mdpad::UiColors c = mdpad::ui_colors(dark);
  color(c.panel);
  left_->labelcolor(c.muted);
  right_->labelcolor(c.muted);
  btn_outline_->color(c.panel);
  btn_source_->color(c.panel);
  zoom_->color(c.panel);
  zoom_->textcolor(c.muted);
  zoom_->input()->color(c.panel);
  zoom_->input()->textcolor(c.text);
  sync_toggle_colors();
  redraw();
}

void StatusBar::resize(int X, int Y, int W, int H) {
  // 子控件坐标是构造时按当时的宽度算死的，resizable(nullptr) 又不让 FLTK 代劳，
  // 窗口变宽后右半截就钉在原地——这里自己跟着重摆。
  Fl_Group::resize(X, Y, W, H);
  btn_outline_->resize(X + 6, Y + 2, 24, H - 4);
  btn_source_->resize(X + 32, Y + 2, 24, H - 4);
  left_->resize(X + 58, Y, W / 2, H);
  right_->resize(X + W / 2, Y, W / 2 - 116, H);
  zoom_->resize(X + W - 104, Y + 2, 92, H - 4);
}

void StatusBar::draw() {
  const mdpad::UiColors c = mdpad::ui_colors(dark_);
  fl_color(c.panel);
  fl_rectf(x(), y(), w(), h());
  fl_color(c.line);
  fl_line(x(), y(), x() + w(), y());
  draw_children();
}
