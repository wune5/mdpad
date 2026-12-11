#include "FindBar.h"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Toggle_Button.H>
#include <FL/fl_draw.H>

#include <cstdio>
#include <cstring>

#include "AppTheme.h"
#include "pmd/MdView.h"

namespace {

/// 空着的输入框画一行灰色提示。Fl_Input 自己没有 placeholder。
/// 回车不交给 Fl_Input 的 FL_WHEN_ENTER_KEY：那个回调要求 changed()，
/// 而 FL_WHEN_CHANGED 每敲一键就清掉 changed 标志，回车永远哑火。
/// 所以在这里直接拦下回车，shift 区分上/下一条。
class HintInput : public Fl_Input {
 public:
  HintInput(int X, int Y, int W, int H, const char *hint)
      : Fl_Input(X, Y, W, H), hint_(hint) {}

  void draw() override {
    Fl_Input::draw();
    if (value()[0] == 0 && Fl::focus() != this) {
      fl_color(FL_INACTIVE_COLOR);
      fl_font(textfont(), textsize());
      fl_draw(hint_, x() + 5, y(), w() - 10, h(), FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
    }
  }

  int handle(int e) override {
    if (e == FL_KEYBOARD) {
      const int k = Fl::event_key();
      if (k == FL_Enter || k == FL_KP_Enter) {
        if (on_enter) on_enter((Fl::event_state() & FL_SHIFT) != 0);
        return 1;
      }
    }
    return Fl_Input::handle(e);
  }

  std::function<void(bool shift)> on_enter;

 private:
  const char *hint_;
};

char lower_ascii(char c) { return (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c; }

/// 在 hay 里找 needle；ci 为真时只折叠 ASCII 大小写（和控件的查找规则一致）。
size_t find_in(const std::string &hay, const std::string &needle, size_t from, bool ci) {
  if (needle.empty() || from > hay.size()) return std::string::npos;
  const size_t n = needle.size();
  for (size_t i = from; i + n <= hay.size(); ++i) {
    size_t k = 0;
    while (k < n) {
      const char a = hay[i + k], b = needle[k];
      if (ci ? lower_ascii(a) != lower_ascii(b) : a != b) break;
      ++k;
    }
    if (k == n) return i;
  }
  return std::string::npos;
}

}  // namespace

std::string mdpad_replace_all(const std::string &src, const std::string &query,
                              const std::string &rep, bool ci, int *count) {
  if (count) *count = 0;
  if (query.empty()) return src;

  std::string out;
  out.reserve(src.size());
  size_t pos = 0;
  int n = 0;
  while (true) {
    const size_t hit = find_in(src, query, pos, ci);
    if (hit == std::string::npos) break;
    out.append(src, pos, hit - pos);
    out += rep;
    pos = hit + query.size();
    ++n;
  }
  if (n == 0) return src;
  out.append(src, pos, std::string::npos);
  if (count) *count = n;
  return out;
}

FindBar::FindBar(int X, int Y, int W, int H, pmd::MdView *view)
    : Fl_Group(X, Y, W, H), view_(view) {
  box(FL_FLAT_BOX);

  auto *fin = new HintInput(X + 8, Y + 6, 200, 24, "查找");
  find_in_ = fin;
  fin->textsize(13);
  fin->when(FL_WHEN_CHANGED);  // 逐键实时找；回车在 on_enter 里拦
  fin->callback(cb_find, this);
  fin->on_enter = [this](bool shift) {
    if (shift) {
      view_->find_prev();
    } else if (!view_->find_next()) {
      do_find();  // 没有活动查找/到末尾时重新定位
    }
    update_count();
  };

  count_ = new Fl_Box(X + 212, Y + 6, 84, 24);
  count_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  count_->labelsize(12);
  count_->box(FL_NO_BOX);

  prev_ = new Fl_Button(X + 298, Y + 6, 26, 24, "@<");
  prev_->callback(cb_prev, this);
  prev_->clear_visible_focus();
  prev_->tooltip("上一个 (Shift+Enter)");

  next_ = new Fl_Button(X + 326, Y + 6, 26, 24, "@>");
  next_->callback(cb_next, this);
  next_->clear_visible_focus();
  next_->tooltip("下一个 (Enter)");

  case_ = new Fl_Toggle_Button(X + 358, Y + 6, 30, 24, "Aa");
  case_->callback(cb_case, this);
  case_->clear_visible_focus();
  case_->labelsize(12);
  case_->tooltip("区分大小写");

  close_ = new Fl_Button(X + 392, Y + 6, 26, 24, "×");
  close_->callback(cb_close, this);
  close_->clear_visible_focus();
  close_->labelsize(15);
  close_->tooltip("关闭 (Esc)");

  auto *rin = new HintInput(X + 8, Y + 38, 200, 24, "替换为");
  repl_in_ = rin;
  rin->textsize(13);
  rin->when(FL_WHEN_CHANGED);
  rin->callback(cb_replace, this);
  rin->on_enter = [this](bool) { do_replace_one(); };

  repl_btn_ = new Fl_Button(X + 212, Y + 38, 64, 24, "替换");
  repl_btn_->callback(cb_replace, this);
  repl_btn_->clear_visible_focus();
  repl_btn_->labelsize(12);

  repl_all_btn_ = new Fl_Button(X + 280, Y + 38, 88, 24, "全部替换");
  repl_all_btn_->callback(cb_replace_all, this);
  repl_all_btn_->clear_visible_focus();
  repl_all_btn_->labelsize(12);

  end();
  resizable(nullptr);
  set_replace_mode(false);
  apply_theme(false);
}

void FindBar::set_replace_mode(bool on) {
  replace_ = on;
  if (repl_in_) repl_in_->show();
  if (repl_btn_) repl_btn_->show();
  if (repl_all_btn_) repl_all_btn_->show();
  if (!on) {
    if (repl_in_) repl_in_->hide();
    if (repl_btn_) repl_btn_->hide();
    if (repl_all_btn_) repl_all_btn_->hide();
  }
  redraw();
}

void FindBar::focus_find() {
  if (!find_in_) return;
  find_in_->take_focus();
  find_in_->position(0, int(std::strlen(find_in_->value())));
}

void FindBar::refind() { do_find(); }

void FindBar::set_view(pmd::MdView *v) {
  if (view_ == v) return;
  if (view_) view_->clear_find();  // 上次命中的高亮属于旧文档
  view_ = v;
  update_count();  // 换目标后按当前查询串重算计数
}

void FindBar::set_query(const char *q, const char *r) {
  if (q) find_in_->value(q);
  if (r) repl_in_->value(r);
  do_find();
}

void FindBar::apply_theme(bool dark) {
  dark_ = dark;
  const mdpad::UiColors c = mdpad::ui_colors(dark);
  color(c.panel);
  count_->labelcolor(c.muted);

  Fl_Input *inputs[] = {find_in_, repl_in_};
  for (Fl_Input *w : inputs) {
    if (!w) continue;
    w->color(dark ? mdpad::fl_rgb(0x2A2F37) : FL_WHITE);
    w->textcolor(c.text);
    w->textsize(13);
  }
  Fl_Widget *btns[] = {prev_, next_, case_, close_, repl_btn_, repl_all_btn_};
  for (Fl_Widget *w : btns) {
    if (!w) continue;
    w->color(c.panel);
    w->labelcolor(c.text);
    w->selection_color(c.accent);
  }
  redraw();
}

int FindBar::handle(int e) {
  if (e == FL_KEYBOARD && Fl::event_key() == FL_Escape) {
    if (on_close) on_close();
    return 1;
  }
  return Fl_Group::handle(e);
}

void FindBar::do_find() {
  const char *q = find_in_->value();
  if (!q || !*q) {
    view_->clear_find();
    update_count();
    return;
  }
  view_->find(q, case_->value() != 0);
  update_count();
}

void FindBar::update_count() {
  char buf[64];
  const char *q = find_in_->value();
  if (!q || !*q) {
    buf[0] = '\0';
  } else if (view_->find_count() == 0) {
    std::snprintf(buf, sizeof buf, "无结果");
  } else {
    std::snprintf(buf, sizeof buf, "%d / %d", view_->find_index() + 1, view_->find_count());
  }
  if (count_->label() == nullptr || std::strcmp(count_->label(), buf) != 0) count_->copy_label(buf);
  count_->redraw();
}

void FindBar::do_replace_one() {
  const char *q = find_in_->value();
  if (!q || !*q) return;
  if (view_->find_index() < 0) {  // 还没定位，先找一次
    do_find();
    if (view_->find_index() < 0) return;
  }
  const int off = view_->find_offset();
  const int len = int(std::strlen(q));  // 源码里命中长度 = 查询串字节数
  const std::string rep = repl_in_->value();
  view_->replace_range(off, len, rep.c_str(), int(rep.size()));
  view_->find(q, case_->value() != 0, off + int(rep.size()));
  update_count();
}

void FindBar::do_replace_all() {
  const std::string q = find_in_->value();
  if (q.empty()) return;
  const std::string rep = repl_in_->value();
  int n = 0;
  const std::string src = view_->source();
  // case_ 打开 = 区分大小写 → 不折叠；关闭时折叠 ASCII 大小写，和控件查找一致
  const std::string out = mdpad_replace_all(src, q, rep, case_->value() == 0, &n);
  if (n == 0) {
    do_find();
    return;
  }
  const int caret = view_->caret_offset();
  // 整篇替换只走一次 replace_range：一条撤销记录，也不用每命中一次就重解析
  view_->replace_range(0, int(src.size()), out.c_str(), int(out.size()));
  view_->set_caret_offset(caret);
  do_find();
}

// ------------------------------------------------------------------ 回调

void FindBar::cb_find(Fl_Widget *, void *v) {
  auto *self = static_cast<FindBar *>(v);
  self->do_find();  // 回车/Shift+回车在 HintInput::on_enter 里处理
}

void FindBar::cb_next(Fl_Widget *, void *v) {
  auto *self = static_cast<FindBar *>(v);
  self->view_->find_next();
  self->update_count();
}

void FindBar::cb_prev(Fl_Widget *, void *v) {
  auto *self = static_cast<FindBar *>(v);
  self->view_->find_prev();
  self->update_count();
}

void FindBar::cb_case(Fl_Widget *, void *v) {
  auto *self = static_cast<FindBar *>(v);
  self->do_find();
}

void FindBar::cb_close(Fl_Widget *, void *v) {
  auto *self = static_cast<FindBar *>(v);
  if (self->on_close) self->on_close();
}

void FindBar::cb_replace(Fl_Widget *w, void *v) {
  auto *self = static_cast<FindBar *>(v);
  if (w == self->repl_in_) {  // 在替换框里按回车 = 替换当前
    self->do_replace_one();
    return;
  }
  self->do_replace_one();
}

void FindBar::cb_replace_all(Fl_Widget *, void *v) {
  auto *self = static_cast<FindBar *>(v);
  self->do_replace_all();
}
