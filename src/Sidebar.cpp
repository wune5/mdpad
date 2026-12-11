#include "Sidebar.h"

#include <FL/Fl_Box.H>
#include <FL/Fl_Browser.H>
#include <FL/Fl_Window.H>
#include <FL/fl_draw.H>

#include <cstdio>
#include <cstdlib>

#include "AppTheme.h"

namespace {

/// 按像素宽度截断，末尾补省略号。Fl_Browser 自己只会硬切，看着像 bug。
std::string ellipsize(const std::string &s, int avail) {
  if (avail <= 24) return s;
  if (fl_width(s.c_str()) <= avail) return s;

  std::string cut;
  size_t i = 0;
  while (i < s.size()) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    size_t n = 1;
    if ((c & 0xE0) == 0xC0) n = 2;
    else if ((c & 0xF0) == 0xE0) n = 3;
    else if ((c & 0xF8) == 0xF0) n = 4;
    if (i + n > s.size()) break;
    const std::string next = cut + s.substr(i, n) + "…";
    if (fl_width(next.c_str()) > avail) break;
    cut += s.substr(i, n);
    i += n;
  }
  return cut.empty() ? s : cut + "…";
}

}  // namespace

/// 大纲列表：**FL_PUSH 即触发跳转**。
///
/// 之前依赖 browser 的 RELEASE 回调（FL_WHEN_RELEASE_ALWAYS），但用户实测
/// 「点了大纲没反应」：日志显示 FL_PUSH 到达（子项已选中、焦点已切换）、
/// RELEASE 之后回调却没触发——概率性丢事件，疑与中文输入法在这对事件之间
/// 抢走鼠标捕获有关。FL_PUSH 必达（它是选中与抢焦点的那一个），
/// 而且按下即跳比等松开更跟手。
class OutlineBrowser : public Fl_Browser {
 public:
  OutlineBrowser(int X, int Y, int W, int H) : Fl_Browser(X, Y, W, H) {}

  /// 命中第 row 行时回调；map 是 Sidebar 的「行 -> 块下标」映射
  std::function<void(int)> pick;
  const std::vector<int> *map = nullptr;

  int handle(int event) override {
    const int r = Fl_Browser::handle(event);
    if (event == FL_PUSH && pick && map && Fl::event_inside(x(), y(), w(), h())) {
      // FL_PUSH 里 browser 已经把选中移到点击行（它自己的 find_item 绝无
      // 行高误差；此前手算行号在 display() 自动滚动后 topline 变化，会点
      // 步骤 4 跳到步骤 5）。点击空白处会 deselect，value()=0，不触发。
      const int row = value();
      if (row >= 1 && size_t(row) <= map->size()) pick((*map)[size_t(row) - 1]);
    }
    return r;
  }
};

Sidebar::Sidebar(int X, int Y, int W, int H) : Fl_Group(X, Y, W, H) {
  box(FL_FLAT_BOX);

  title_ = new Fl_Box(X + 12, Y + 8, W - 24, 20, "大纲");
  title_->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  title_->labelfont(FL_HELVETICA);
  title_->labelsize(12);
  title_->box(FL_NO_BOX);

  list_ = new OutlineBrowser(X, Y + 32, W, H - 32);
  list_->type(FL_HOLD_BROWSER);
  list_->has_scrollbar(Fl_Browser_::VERTICAL);
  list_->textsize(13);
  list_->textfont(FL_HELVETICA);
  list_->box(FL_FLAT_BOX);
  // 跳转由 OutlineBrowser::handle 在 FL_PUSH 里触发；browser 自己的
  // RELEASE 回调不再使用（会丢，见上）
  list_->pick = [this](int block) {
    if (on_pick) on_pick(block);
  };
  list_->map = &blocks_;
  list_->when(FL_WHEN_RELEASE_ALWAYS);  // 仅保留选中视觉行为，不再依赖它跳转

  end();
  resizable(list_);
  apply_theme(false);
}

void Sidebar::add_entry(const std::string &text, int level, int block) {
  int lv = level < 1 ? 1 : (level > 6 ? 6 : level);
  std::string line;
  for (int k = 1; k < lv; ++k) line += "    ";
  line += text.empty() ? "（空标题）" : text;

  fl_font(list_->textfont(), list_->textsize());
  const int avail = list_->w() - 14;
  list_->add(ellipsize(line, avail).c_str());
  blocks_.push_back(block);
}

void Sidebar::rebuild(const pmd::Document &doc) {
  const int keep = list_->value();
  list_->clear();
  blocks_.clear();

  for (size_t i = 0; i < doc.blocks.size(); ++i) {
    const pmd::Block &b = doc.blocks[i];
    if (b.kind != pmd::BlockKind::Heading) continue;

    std::string text;
    for (const pmd::Span &sp : b.spans) text += sp.text;
    add_entry(text, b.level, int(i));
  }

  if (blocks_.empty()) list_->add("（这篇还没有标题）");
  if (keep > 0 && keep <= list_->size()) list_->value(keep);
  list_->redraw();
}

void Sidebar::rebuild_from_source(const std::string &src) {
  const int keep = list_->value();
  list_->clear();
  blocks_.clear();

  // 源码模式是「一行一块」，所以行号就是块下标——点击跳转那一套完全不用改。
  // 标题按行首的 `#{1,6} ` 认，够用了；真要精确的解析结果，切回渲染模式即可。
  // 围栏代码块（``` / ~~~）里的 `#` 是注释不是标题，必须跳过——
  // bash 脚本文档里满地都是 `# 注释`，不跳的话大纲全是假条目。
  int line = 0;
  size_t i = 0;
  bool in_fence = false;
  char fence_ch = 0;
  int fence_len = 0;
  while (i <= src.size()) {
    const size_t nl = src.find('\n', i);
    const size_t end = (nl == std::string::npos) ? src.size() : nl;

    // 围栏行：行首最多 3 个空格后跟 3 个以上的 ` 或 ~；
    // 开始围栏可带 info string（```bash），结束围栏后面必须全是空白。
    size_t f = i;
    int indent = 0;
    while (f < end && src[f] == ' ' && indent < 3) {
      ++f;
      ++indent;
    }
    if (f < end && (src[f] == '`' || src[f] == '~')) {
      const char ch = src[f];
      int run = 0;
      size_t g = f;
      while (g < end && src[g] == ch) {
        ++g;
        ++run;
      }
      if (run >= 3) {
        bool blank_tail = true;
        for (size_t t = g; t < end; ++t)
          if (src[t] != ' ' && src[t] != '\t') blank_tail = false;
        // 反引号围栏的 info string 里不允许再出现反引号（CommonMark 规则）
        bool info_ok = true;
        if (ch == '`')
          for (size_t t = g; t < end; ++t)
            if (src[t] == '`') info_ok = false;

        if (!in_fence) {
          if (blank_tail || info_ok) {
            in_fence = true;
            fence_ch = ch;
            fence_len = run;
          }
        } else if (ch == fence_ch && run >= fence_len && blank_tail) {
          in_fence = false;
        }
        if (in_fence || blank_tail) {
          // 围栏行本身（无论开、关、内部）都不当标题
          if (nl == std::string::npos) break;
          i = nl + 1;
          ++line;
          continue;
        }
      }
    }

    if (!in_fence) {
      int level = 0;
      size_t k = i;
      while (k < end && src[k] == '#' && level < 6) {
        ++k;
        ++level;
      }
      if (level > 0 && k < end && src[k] == ' ') {
        while (k < end && src[k] == ' ') ++k;
        std::string text = src.substr(k, end - k);
        // 闭合写法 `## 标题 ##` 的尾巴不算标题文字
        while (!text.empty() && (text.back() == '#' || text.back() == ' ')) text.pop_back();
        add_entry(text, level, line);
      }
    }

    if (nl == std::string::npos) break;
    i = nl + 1;
    ++line;
  }

  if (blocks_.empty()) list_->add("（这篇还没有标题）");
  if (keep > 0 && keep <= list_->size()) list_->value(keep);
  list_->redraw();
}

// 当前小节 = 最后一个「块下标 <= 视野顶部」的标题。块下标在文档里单调递增，
// 所以从前往后扫到第一个超过它的就停。
bool Sidebar::contains_block(int block) const {
  if (block < 0) return false;
  for (int b : blocks_)
    if (b == block) return true;
  return false;
}

int Sidebar::active_block() const {
  if (!list_) return -1;
  const int row = list_->value();
  if (row < 1 || size_t(row) > blocks_.size()) return -1;
  return blocks_[size_t(row) - 1];
}

bool Sidebar::dev_row_info(int row, int *block, int *sx, int *sy) const {
  if (!list_) return false;
  if (row < 1 || size_t(row) > blocks_.size()) return false;
  // 行高按 Fl_Browser 的实现：textsize + 2 + linespacing（linespacing 默认 2）
  const int item_h = list_->textsize() + 4;
  // widget 坐标是相对父级的：list_ 在本 group 内，本 group 在窗口内，都要累加
  const int item_y = this->y() + list_->y() + (row - 1) * item_h + item_h / 2;
  const int y = list_->window()->y_root() + item_y;
  const int x = list_->window()->x_root() + this->x() + list_->x() + list_->w() / 2;
  if (block) *block = blocks_[size_t(row) - 1];
  if (sx) *sx = x;
  if (sy) *sy = y;
  return true;
}

int Sidebar::dev_value_row() const { return list_ ? list_->value() : 0; }

void Sidebar::set_active_block(int block) {
  if (blocks_.empty() || block < 0) return;

  int idx = -1;
  for (size_t i = 0; i < blocks_.size(); ++i) {
    if (blocks_[i] > block) break;
    idx = int(i);
  }

  // 视野停在第一个标题之前（文档开头的引言段），此时不属于任何一节
  const int want = idx < 0 ? 0 : idx + 1;
  if (list_->value() == want) return;

  list_->value(want);

  // 只在当前项滚出视野时把列表带过去，否则会跟用户自己的拖动打架
  if (want > 0) {
    const int item_h = list_->textsize() + 8;
    const int rows = list_->h() / (item_h > 0 ? item_h : 1);
    const int top = list_->topline();
    if (want < top || want >= top + rows) list_->make_visible(want);
  }
  list_->redraw();
}

void Sidebar::apply_theme(bool dark) {
  dark_ = dark;
  const mdpad::UiColors c = mdpad::ui_colors(dark);
  color(c.panel);
  title_->labelcolor(c.muted);
  list_->color(c.panel);
  list_->textcolor(c.text);
  list_->selection_color(c.accent);
  redraw();
}

void Sidebar::draw() {
  Fl_Group::draw();
  const mdpad::UiColors c = mdpad::ui_colors(dark_);
  fl_color(c.line);
  fl_line(x() + w() - 1, y(), x() + w() - 1, y() + h());
}
