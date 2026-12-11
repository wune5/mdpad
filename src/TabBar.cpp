#include "TabBar.h"

#include <FL/Fl.H>
#include <FL/fl_draw.H>

#include <cstdio>
#include <cstdlib>
#include <climits>

#include "AppTheme.h"

namespace {

constexpr int kPadX = 10;       ///< tab 内文字左/右留白
constexpr int kCloseW = 18;     ///< 关闭按钮区宽
constexpr int kTabMaxW = 210;   ///< 单个 tab 上限
constexpr int kTabMinW = 72;    ///< 溢出时压缩到的下限

}  // namespace

TabBar::TabBar(int X, int Y, int W, int H) : Fl_Group(X, Y, W, H) {
  box(FL_FLAT_BOX);
  end();  // 恢复 FLTK 的 parent 链：current(0) 会断链，之后创建的
          // Sidebar/FindBar/StatusBar 都挂不上主窗口（状态栏丢失的根因）
}

void TabBar::set_items(const std::vector<Item> &items, int current) {
  items_ = items;
  current_ = (current >= 0 && current < int(items.size())) ? current : -1;
  if (hover_ >= int(items_.size())) hover_ = -1;
  hover_close_ = -1;
  redraw();
}

void TabBar::apply_theme(bool dark) {
  dark_ = dark;
  color(mdpad::ui_colors(dark).panel);
  redraw();
}

int TabBar::tab_rect(int idx, int &x0, int &x1) const {
  fl_font(FL_HELVETICA, 12);
  const int avail = w() - 2;
  // 先按内容宽度排，放不下整体压缩到下限，再放不下的 tab 不画
  int total = 0;
  std::vector<int> ws(items_.size(), 0);
  for (size_t i = 0; i < items_.size(); ++i) {
    const int tw = int(fl_width(items_[i].title.c_str())) + 1 +
                   (items_[i].dirty ? int(fl_width(" *")) : 0);
    ws[i] = std::min(kTabMaxW, kPadX * 2 + kCloseW + tw);
    total += ws[i];
  }
  if (total > avail && !items_.empty()) {
    const int each = std::max(kTabMinW, avail / int(items_.size()));
    for (int &v : ws) v = each;
    total = each * int(items_.size());
  }
  x0 = x() + 1;
  for (int i = 0; i < idx; ++i) x0 += ws[size_t(i)];
  if (idx >= int(ws.size())) return 0;
  x1 = x0 + ws[size_t(idx)];
  return ws[size_t(idx)];
}

int TabBar::close_x(int idx) const {
  int x0 = 0, x1 = 0;
  if (tab_rect(idx, x0, x1) <= 0) return INT_MAX;
  return x1 - kCloseW - 4;
}

int TabBar::tab_at(int cx) const {
  for (int i = 0; i < int(items_.size()); ++i) {
    int x0 = 0, x1 = 0;
    if (tab_rect(i, x0, x1) > 0 && cx >= x0 && cx < x1) return i;
  }
  return -1;
}

int TabBar::handle(int e) {
  const int cx = Fl::event_x();
  const int cy = Fl::event_y();
  if (const char *dbg = std::getenv("PMD_IME_LOG")) {
    if (dbg[0] != '0')
      std::fprintf(stderr, "[tab] e=%d cx=%d cy=%d (bar y=%d h=%d)\n", e, cx,
                   cy, y(), h());
  }
  switch (e) {
    case FL_MOVE: {
      // 事件坐标是窗口系的,横竖都要落在条内才算;条内底部 3px(分隔线上
      // 的缝)不算——那里视觉上是「标签下方」,悬停不该点亮、点击不该切换。
      // 没有这层防御,IME/别的窗口送来的怪坐标 MOVE(实测见过 cx=-68)会
      // 把悬停高亮点亮在错误的 tab 上。
      const bool in_bar = cy >= y() && cy < y() + h() - 3;
      if (!in_bar) {
        if (hover_ != -1) {
          hover_ = -1;
          hover_close_ = -1;
          redraw();
        }
        return (cy >= y() && cy < y() + h()) ? 1 : Fl_Group::handle(e);
      }
      const int t = tab_at(cx);
      const int c = (t >= 0 && cx >= close_x(t)) ? t : -1;
      if (t != hover_ || c != hover_close_) {
        hover_ = t;
        hover_close_ = c;
        redraw();
      }
      return 1;
    }
    case FL_LEAVE:
      if (hover_ != -1) {
        hover_ = -1;
        hover_close_ = -1;
        redraw();
      }
      return 1;
    case FL_PUSH: {
      // 同 FL_MOVE:底部缝和越界的点击不截留(底缝 return 0 让事件落空;
      // 越界的本来就不是我们的)
      const bool in_bar = cy >= y() && cy < y() + h() - 3;
      if (!in_bar) return cy >= y() && cy < y() + h() ? 1 : Fl_Group::handle(e);
      const int t = tab_at(cx);
      if (Fl::event_button() == 2 && t >= 0) {  // 中键关闭
        if (on_close) on_close(t);
        return 1;
      }
      if (Fl::event_button() == 3 && t >= 0) {  // 右键：交给宿主弹菜单
        if (on_context) on_context(t);
        return 1;
      }
      if (Fl::event_button() != 1) return 1;
      if (t < 0) {
        if (Fl::event_clicks() && on_new) on_new();  // 双击空白新建
        return 1;
      }
      if (cx >= close_x(t)) {
        if (on_close) on_close(t);
        return 1;
      }
      if (on_switch && t != current_) on_switch(t);
      return 1;
    }
    default:
      return Fl_Group::handle(e);
  }
}

void TabBar::draw() {
  const mdpad::UiColors c = mdpad::ui_colors(dark_);
  fl_color(c.panel);
  fl_rectf(x(), y(), w(), h());
  fl_color(c.line);
  fl_line(x(), y() + h() - 1, x() + w(), y() + h() - 1);  // 底部分隔线

  fl_font(FL_HELVETICA, 12);
  for (int i = 0; i < int(items_.size()); ++i) {
    int x0 = 0, x1 = 0;
    const int wd = tab_rect(i, x0, x1);
    if (wd <= 0) break;
    const int top = y();
    const int bh = h() - 1;
    const bool cur = (i == current_);
    const bool hov = (i == hover_);

    if (cur) {
      // 当前：亮底 + 顶部 accent 条
      fl_color(dark_ ? mdpad::fl_rgb(0x2A2E35) : FL_WHITE);
      fl_rectf(x0, top, wd, bh);
      fl_color(c.accent);
      fl_rectf(x0, top, wd, 2);
    } else if (hov) {
      fl_color(dark_ ? mdpad::fl_rgb(0x303640) : mdpad::fl_rgb(0xE8EBEF));
      fl_rectf(x0, top, wd, bh);
    }
    if (i > 0) {  // tab 间分隔线（当前 tab 的亮底会盖掉它，视觉上是断开的）
      fl_color(c.line);
      fl_line(x0, top + 4, x0, top + bh - 4);
    }

    // 关闭 ×
    const int cx0 = close_x(i);
    const int ccx = cx0 + (kCloseW - 2) / 2;
    const int ccy = top + bh / 2;
    if (i == hover_close_) {
      fl_color(dark_ ? mdpad::fl_rgb(0xE05555) : mdpad::fl_rgb(0xC74040));
      fl_rectf(cx0, top + 3, kCloseW - 2, bh - 7);
    }
    fl_color(i == hover_close_ ? (dark_ ? FL_WHITE : FL_WHITE)
                               : (cur ? c.text : c.muted));
    fl_line(ccx - 3, ccy - 3, ccx + 3, ccy + 3);
    fl_line(ccx - 3, ccy + 3, ccx + 3, ccy - 3);

    // 标题（截断到关闭按钮左侧，放不下加省略号）；脏标记 * 永远保留在
    // 末尾——标题再长也不能把它挤掉，否则看不出文档改没改
    const int tx = x0 + kPadX;
    const int tw_avail = cx0 - tx - 2;
    fl_color(cur ? c.text : c.muted);
    const std::string suffix = items_[i].dirty ? " *" : "";
    std::string shown = items_[i].title;
    if (tw_avail > 8 &&
        int(fl_width((shown + suffix).c_str())) > tw_avail) {
      while (shown.size() > 3 &&
             int(fl_width((shown + "..." + suffix).c_str())) > tw_avail)
        shown.resize(shown.size() - 1);
      shown += "...";
    }
    shown += suffix;
    fl_draw(shown.c_str(), tx, top, tw_avail, bh,
            FL_ALIGN_LEFT | FL_ALIGN_CENTER);
  }
}
