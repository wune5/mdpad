#include "AppWindow.h"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Menu_Item.H>
#include <ctime>
#include <ctime>
#include <FL/Fl_Native_File_Chooser.H>
#include <FL/Fl_PDF_File_Surface.H>
#include <FL/Fl_Printer.H>
#include <FL/Fl_Toggle_Button.H>
#include <FL/fl_ask.H>
#include <FL/fl_draw.H>
#include <FL/fl_utf8.h>
#include <FL/filename.H>  // fl_open_uri：关于框里的 GitHub 链接

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <system_error>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#  include <ole2.h>      // RevokeDragDrop（LEAN_AND_MEAN 不带它）
#  include <shellapi.h>  // ShellExecuteW（LEAN_AND_MEAN 不带它）
#  include <FL/x.H>      // fl_xid()；必须在 windows.h 之后——它裸引 windows.h，
                         // 先 include 会把 min/max 宏带进来毒化 std::min/std::max
#endif

#include "AppTheme.h"
#include "DocFile.h"
#include "EditorPane.h"
#include "FileAssoc.h"
#include "FindBar.h"
#include "Preview.h"
#include "Sidebar.h"
#include "StatusBar.h"
#include "TabBar.h"
namespace pmd {
bool code_format_supported(const std::string &lang);  // MdFormat.h(src 私有头)
}
#include "pmd/MdHtml.h"
#include "pmd/MdLayout.h"
#include "pmd/MdView.h"

namespace {

namespace fs = std::filesystem;

double now_sec() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

constexpr int kMenuH = 26;
constexpr int kToolH = 34;
constexpr int kTabH = 30;  ///< 标签栏高度
constexpr int kStatusH = 24;
constexpr int kSideDefaultW = 212;  ///< 大纲栏默认宽(可拖拽调整,持久化)

/// 工具栏按钮：FLTK 自带的按钮边框太重，这里只画悬浮/按下的底色，其余靠文字。
class ToolButton : public Fl_Button {
 public:
  ToolButton(int X, int Y, int W, int H, const char *L) : Fl_Button(X, Y, W, H, L) {
    box(FL_FLAT_BOX);
  }

  void hover_color(Fl_Color c) { hover_ = c; }
  void draw() override {
    if (Fl::pushed() == this || hovered_) {
      fl_color(hover_);
      fl_rectf(x() + 1, y() + 1, w() - 2, h() - 2);
    }
    draw_label();
  }

  int handle(int e) override {
    if (e == FL_ENTER) {
      hovered_ = true;
      redraw();
      return 1;
    }
    if (e == FL_LEAVE) {
      hovered_ = false;
      redraw();
      return 1;
    }
    return Fl_Button::handle(e);
  }

 private:
  Fl_Color hover_ = FL_LIGHT2;
  bool hovered_ = false;
};

const char *kWelcome =
    "# 欢迎用 mdpad\n"
    "\n"
    "左边是大纲，中间是正文，所见即所得——标题真的更大，表格是真网格。\n"
    "\n"
    "## 现在就能用\n"
    "\n"
    "- `Ctrl+O` 打开、`Ctrl+S` 保存、`Ctrl+N` 新建\n"
    "- 把 `.md` 文件直接拖进窗口\n"
    "- 点左边的大纲跳到对应标题\n"
    "- 列表里回车自动延续，表格里 `Tab` 跳格\n"
    "\n"
    "## 快捷键\n"
    "\n"
    "| 按键 | 作用 |\n"
    "| :--- | :--- |\n"
    "| `Ctrl+Z` / `Ctrl+Y` | 撤销 / 重做 |\n"
    "| `F9` | 收起或展开侧栏 |\n"
    "| `Ctrl+Q` | 退出 |\n"
    "\n"
    "> 这一段是引用，左边那条竖线会跟着内容长。\n"
    "\n"
    "```cpp\n"
    "// 代码块保留原有缩进和等宽字体\n"
    "int main() { return 0; }\n"
    "```\n"
    "\n"
    "改点东西试试，标题栏会多一个 `*`。\n";

#ifdef _WIN32
/// UTF-8 ↔ UTF-16（宽字符）。注册表、temp 路径这些 Windows API 来回要用。
std::wstring utf8_to_wide(const std::string &s) {
  if (s.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  if (n <= 0) return std::wstring();
  std::wstring w(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
  return w;
}

std::string wide_to_utf8(const std::wstring &w) {
  if (w.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()),
                                    nullptr, 0, nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string s(size_t(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), &s[0], n, nullptr, nullptr);
  return s;
}

/// 欢迎页落成 %TEMP%\mdpad\欢迎.md 这个真文件，每次启动重写（temp 本来就可丢，
/// 内容跟程序走）。它有路径，和「未命名新建」彻底隔离：blank_tab 不复用它、
/// Ctrl+N 不碰它。建不出来返回空串，调用方退回内置欢迎文本。
std::string ensure_welcome_file() {
  wchar_t wtmp[MAX_PATH];
  if (GetTempPathW(MAX_PATH, wtmp) == 0) return {};
  std::wstring dir = std::wstring(wtmp) + L"mdpad";
  CreateDirectoryW(dir.c_str(), nullptr);  // 已存在就失败，无所谓
  const std::wstring wpath = dir + L"\\" + utf8_to_wide("欢迎.md");
  FILE *fp = _wfopen(wpath.c_str(), L"wb");
  if (!fp) return {};
  const size_t len = std::strlen(kWelcome);
  const bool wrote = std::fwrite(kWelcome, 1, len, fp) == len;
  std::fclose(fp);
  if (!wrote) return {};
  return wide_to_utf8(wpath);
}
#endif

/// 菜单标签里 / & _ 都有特殊含义，文件名里带这些字符会拆坏菜单结构
std::string menu_safe(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    if (c == '/') out += "／";
    else if (c == '&') out += "&&";
    else if (c == '_') out += "__";
    else out.push_back(c);
  }
  return out;
}

/// GitHub 风格的标题锚点 slug：ASCII 转小写；丢标点（含全角、破折号）；
/// 空格转 -；保留字母数字、-、_ 和 CJK/假名等「文字类」多字节字符。
/// 「11. adj_factor — 复权因子」→「11-adj_factor--复权因子」。
std::string github_slug(const std::string &text) {
  // 粗粒度的 Unicode 文字判定：覆盖中/日/韩/希腊/西里尔/阿拉伯/拉丁扩展。
  // 拿不到 ICU，逐字符查区间足够用——锚点里真正要紧的是 CJK 保留、标点丢弃。
  auto is_word_cp = [](unsigned int cp) -> bool {
    if (cp < 0x80) return false;  // ASCII 走外面那条路
    return (cp >= 0xC0 && cp <= 0x17F && cp != 0xD7 && cp != 0xF7) ||  // 拉丁字母
           (cp >= 0x370 && cp <= 0x3FF) ||                             // 希腊
           (cp >= 0x400 && cp <= 0x4FF) ||                             // 西里尔
           (cp >= 0x5D0 && cp <= 0x5EA) ||                             // 希伯来
           (cp >= 0x600 && cp <= 0x6FF) ||                             // 阿拉伯
           (cp >= 0x900 && cp <= 0x97F) ||                             // 天城文
           (cp >= 0x3040 && cp <= 0x30FF) ||                           // 假名
           (cp >= 0x3400 && cp <= 0x4DBF) ||                           // CJK 扩展 A
           (cp >= 0x4E00 && cp <= 0x9FFF) ||                           // CJK 基本区
           (cp >= 0xAC00 && cp <= 0xD7AF) ||                           // 谚文
           (cp >= 0xF900 && cp <= 0xFAFF) ||                           // CJK 兼容
           (cp >= 0x20000 && cp <= 0x2FA1F);                           // CJK 扩展 B+
  };

  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    const unsigned char c = text[i];
    if (c < 0x80) {
      if (std::isalnum(c))
        out += static_cast<char>(std::tolower(c));
      else if (c == ' ' || c == '\t')
        out += '-';
      else if (c == '-' || c == '_')
        out += static_cast<char>(c);
      ++i;
      continue;
    }
    // 解 UTF-8 码点（容错：非法首字节按两字节跳，避免死循环）
    unsigned int cp = 0;
    size_t len = 1;
    if (c >= 0xF0 && i + 3 < text.size()) {
      cp = (unsigned(c & 0x07) << 18) | (unsigned(text[i + 1] & 0x3F) << 12) |
           (unsigned(text[i + 2] & 0x3F) << 6) | unsigned(text[i + 3] & 0x3F);
      len = 4;
    } else if (c >= 0xE0 && i + 2 < text.size()) {
      cp = (unsigned(c & 0x0F) << 12) | (unsigned(text[i + 1] & 0x3F) << 6) |
           unsigned(text[i + 2] & 0x3F);
      len = 3;
    } else if (c >= 0xC0 && i + 1 < text.size()) {
      cp = (unsigned(c & 0x1F) << 6) | unsigned(text[i + 1] & 0x3F);
      len = 2;
    } else {
      ++i;
      continue;
    }
    if (is_word_cp(cp)) out.append(text, i, len);
    i += len;
  }
  return out;
}

/// 关于框里的可点击链接：蓝色 + 下划线 + 手型光标，点开浏览器
class LinkBox : public Fl_Box {
 public:
  LinkBox(int X, int Y, int W, int H, const char *url)
      : Fl_Box(X, Y, W, H, url), url_(url) {
    box(FL_FLAT_BOX);
    labelfont(FL_HELVETICA);
    align(FL_ALIGN_LEFT | FL_ALIGN_CENTER | FL_ALIGN_INSIDE);
  }

  void draw() override {
    Fl_Box::draw();
    fl_color(labelcolor());
    fl_font(labelfont(), labelsize());
    const int tw = int(fl_width(label() ? label() : ""));
    fl_line(x(), y() + h() - 3, x() + tw + 2, y() + h() - 3);
  }

  int handle(int e) override {
    switch (e) {
      case FL_ENTER:
        fl_cursor(FL_CURSOR_HAND);
        return 1;
      case FL_LEAVE:
        fl_cursor(FL_CURSOR_DEFAULT);
        return 1;
      case FL_PUSH:
        fl_open_uri(url_.c_str());
        return 1;
      default:
        return Fl_Box::handle(e);
    }
  }

 private:
  std::string url_;
};

/// 菜单栏：下拉菜单弹出期间套用 FLTK 经典菜单外观（灰底、深蓝选中条、/// 14pt、凸边框），和右键弹出的上下文菜单完全一致——FLTK 的下拉样式
/// 跟着菜单栏控件自身的 color/selection_color/textsize 走，而这些属性
/// 同时也画菜单栏本身，所以只能在弹出（模态，handle 返回时已关闭）的
/// 前后临时切换。
class MenuBar : public Fl_Menu_Bar {
 public:
  MenuBar(int X, int Y, int W, int H) : Fl_Menu_Bar(X, Y, W, H) {}
  Fl_Color theme_bg = FL_GRAY;          ///< 主题面板色（apply_theme 更新）
  Fl_Color theme_sel = FL_SELECTION_COLOR;
  int theme_textsize = 13;

  int handle(int e) override {
    if (e == FL_PUSH || e == FL_KEYBOARD) {
      color(FL_GRAY);
      selection_color(FL_SELECTION_COLOR);
      textsize(FL_NORMAL_SIZE);
      const int r = Fl_Menu_Bar::handle(e);
      color(theme_bg);
      selection_color(theme_sel);
      textsize(theme_textsize);
      redraw();
      return r;
    }
    return Fl_Menu_Bar::handle(e);
  }
};

}  // namespace

AppWindow *AppWindow::instance_ = nullptr;

AppWindow::AppWindow()
    : Fl_Double_Window(1000, 740, "mdpad"), prefs_(Fl_Preferences::USER, "pyle", "mdpad") {
  instance_ = this;
  box(FL_FLAT_BOX);
  size_range(640, 420);

  build_ui();
  load_prefs();
  // 上次退出时的字号档位直接落到状态下拉里，别等第一个 tick；
  // 大纲按钮的按下态也要跟上（源码模式不恢复，按钮默认抬起）
  status_->set_zoom_pct(int(std::max(10, std::min(26, mdpad::kBaseFontSize + zoom_)) * 100.0 / mdpad::kBaseFontSize + 0.5));
  status_->set_outline_on(sidebar_visible_);
  build_menu();
  apply_theme();
  editor_->view()->reveal_markers(reveal_);  // 配置里可能关着
  editor_->view()->source_mode(source_);
  editor_->view()->typewriter(typewriter_);
  editor_->view()->content_em(write_em_);  // 写作宽度（Typora 式居中，打印联动）
  layout_children();
  update_title();

  callback(cb_close, this);
  resizable(nullptr);
  Fl::add_timeout(0.3, cb_tick, this);
}

AppWindow::~AppWindow() {
  Fl::remove_timeout(cb_tick, this);
  Fl::remove_timeout(cb_rebuild_menu, this);
  if (preview_) { preview_->hide(); delete preview_; preview_ = nullptr; }
  if (instance_ == this) instance_ = nullptr;
}

void AppWindow::build_ui() {
  menu_ = new MenuBar(0, 0, w(), kMenuH);
  menu_->box(FL_FLAT_BOX);
  menu_->menu_box(FL_UP_BOX);  // 下拉弹层带凸边框（菜单栏本身仍是平的）
  menu_->labelsize(13);
  menu_->textsize(13);
  menu_->textfont(FL_HELVETICA);

  build_toolbar();

  tabbar_ = new TabBar(0, kMenuH + kToolH, w(), kTabH);
  tabbar_->on_switch = [this](int idx) { switch_to(idx); };
  tabbar_->on_close = [this](int idx) { close_tab(idx); };
  tabbar_->on_context = [this](int idx) { show_tab_menu(idx); };
  tabbar_->on_new = [this] { new_doc(); };

  side_ = new Sidebar(0, kMenuH + kToolH + kTabH, side_w_,
                      h() - kMenuH - kToolH - kTabH - kStatusH);
  side_->on_pick = [this](int block) { goto_block(block); };

  editor_ = new EditorPane(side_w_, kMenuH + kToolH + kTabH, w() - side_w_,
                           h() - kMenuH - kToolH - kTabH - kStatusH);
  tabs_.push_back(editor_);
  cur_ = 0;
  setup_pane(editor_);

  find_ = new FindBar(side_w_, kMenuH + kToolH + kTabH, w() - side_w_, 36,
                      editor_->view());
  find_->on_close = [this] { hide_find(); };
  find_->hide();

  status_ = new StatusBar(0, h() - kStatusH, w(), kStatusH);
  status_->zoom_callback(cb_zoom_pct, this);
  status_->outline_callback(cb_status_outline, this);
  status_->source_callback(cb_status_source, this);
  refresh_tabs();
}

void AppWindow::setup_pane(EditorPane *p) {
  if (!p) return;
  add(p);
  // 新 pane 不走全局 apply_theme（那只遍历已有 tabs_），默认主题在暗色
  // 模式下会白一块、emoji 字体也没指过去——建好立刻应用当前主题。
  p->apply_theme(dark_, zoom_);
  p->on_change = [this] {
    outline_dirty_ = true;
    last_change_ = now_sec();
    update_title();
    update_status();
  };
  // 滚动时立刻让大纲高亮跟上；只靠定时器的话，拖滚动条时高亮是每 0.3 秒跳一格。
  p->view()->on_scroll = [this] { sync_outline_follow(); };
  p->view()->on_link = [this](const std::string &url) { handle_link(url); };
  p->view()->on_context_menu = [this](const std::string &link) {
    show_context_menu(link);
  };
  p->on_drop_file = [this](const std::string &path) { open_path(path); };
  p->on_drop_image = [this](const std::string &path) { insert_image_file(path); };
}

std::string AppWindow::tab_title(EditorPane *p) {
  if (!p) return {};
  // 只放文件名；脏标记由 TabBar 按 Item.dirty 另画（截断时不会被吃掉）
  return p->path().empty() ? "未命名" : mdpad::file_name(p->path());
}

void AppWindow::refresh_tabs() {
  if (!tabbar_) return;
  std::vector<TabBar::Item> items;
  items.reserve(tabs_.size());
  for (EditorPane *p : tabs_) items.push_back({tab_title(p), p->dirty()});
  tabbar_->set_items(items, cur_);
}

void AppWindow::switch_to(int idx) {
  if (idx < 0 || idx >= int(tabs_.size()) || idx == cur_) return;
  if (editor_) editor_->hide();
  cur_ = idx;
  editor_ = tabs_[size_t(idx)];
  editor_->show();
  layout_children();
  if (find_) find_->set_view(editor_->view());  // 无条件重绑，visible 判断会让隐藏期间切 tab 后指向旧文档
  update_title();
  update_status();
  outline_dirty_ = true;
  rebuild_outline();
  editor_->view()->take_focus();
}

void AppWindow::close_tab(int idx) {
  if (idx < 0 || idx >= int(tabs_.size())) return;
  EditorPane *p = tabs_[size_t(idx)];
  if (!maybe_save_pane(p)) return;  // 用户取消
  const bool closing_current = (idx == cur_);
  tabs_.erase(tabs_.begin() + idx);
  p->hide();
  Fl::delete_widget(p);

  if (tabs_.empty()) {
    // 最后一个也关：复用为空白新建文档，窗口永远不空。
    // 欢迎页不掺和这一步——它只活在启动时（temp 里的真文件），关闭场景一律出新建。
    EditorPane *p2 = new EditorPane(side_w_, kMenuH + kToolH + kTabH, w() - side_w_,
                                    h() - kMenuH - kToolH - kTabH - kStatusH);
    p2->new_document("");
    tabs_.push_back(p2);
    cur_ = 0;
    editor_ = p2;
    setup_pane(p2);
    p2->show();
  } else {
    const int next = closing_current ? std::min(idx, int(tabs_.size()) - 1)
                                     : (idx < cur_ ? cur_ - 1 : cur_);
    editor_ = tabs_[size_t(next)];
    cur_ = next;
    editor_->show();
  }
  if (find_) find_->set_view(editor_->view());  // 无条件重绑（同 switch_to）
  layout_children();
  update_title();
  update_status();
  outline_dirty_ = true;
  rebuild_outline();
  refresh_tabs();
  editor_->view()->take_focus();
}

int AppWindow::tab_of_path(const std::string &path) const {
  if (path.empty()) return -1;
  for (size_t i = 0; i < tabs_.size(); ++i)
    if (tabs_[i]->path() == path) return int(i);
  return -1;
}

int AppWindow::blank_tab() const {
  for (size_t i = 0; i < tabs_.size(); ++i) {
    EditorPane *p = tabs_[i];
    if (p->path().empty() && !p->dirty()) return int(i);
  }
  return -1;
}

bool AppWindow::maybe_save_pane(EditorPane *p) {
  if (!p || !p->dirty()) return true;
  const std::string name =
      p->path().empty() ? std::string("未命名") : mdpad::file_name(p->path());
  const int r = fl_choice("「%s」有未保存的修改，要先保存吗？", "取消", "不保存", "保存", name.c_str());
  if (r == 1) return true;   // 不保存
  if (r == 2) {              // 保存（pane 可能不是当前 tab，切过去再走 save 流程）
    const int idx = int(std::find(tabs_.begin(), tabs_.end(), p) - tabs_.begin());
    if (idx >= int(tabs_.size())) return false;
    if (idx != cur_) switch_to(idx);
    return save();
  }
  return false;              // 取消
}

void AppWindow::build_toolbar() {
  toolbar_ = new Fl_Box(0, kMenuH, w(), kToolH);
  toolbar_->box(FL_FLAT_BOX);
  toolbar_line_ = new Fl_Box(0, kMenuH + kToolH - 1, w(), 1);
  toolbar_line_->box(FL_FLAT_BOX);

  struct Def {
    const char *label;
    const char *tip;
    Fmt fmt;
  };
  static const Def defs[] = {
      {"B", "粗体 (Ctrl+B)", Fmt::Bold},
      {"I", "斜体 (Ctrl+I)", Fmt::Italic},
      {"S", "删除线 (Ctrl+Shift+X)", Fmt::Strike},
      {"<>", "行内代码 (Ctrl+`)", Fmt::InlineCode},
      {"链接", "插入链接 (Ctrl+K)", Fmt::Link},
      {"H1", "一级标题 (Ctrl+1)", Fmt::H1},
      {"H2", "二级标题 (Ctrl+2)", Fmt::H2},
      {"H3", "三级标题 (Ctrl+3)", Fmt::H3},
      {"正文", "去掉标题/列表/引用标记 (Ctrl+0)", Fmt::Plain},
      {"列表", "无序列表 (Ctrl+Shift+U)", Fmt::BulletList},
      {"1.", "有序列表 (Ctrl+Shift+O)", Fmt::NumberedList},
      {"引用", "引用 (Ctrl+Shift+Q)", Fmt::Quote},
      {"代码块", "代码块 (Ctrl+Shift+C)", Fmt::CodeBlock},
      {"表格", "插入表格 (Ctrl+Shift+T)", Fmt::Table},
      {"---", "分隔线 (Ctrl+Shift+R)", Fmt::Rule},
  };

  fl_font(FL_HELVETICA, 12);
  int x = 8;
  for (const Def &d : defs) {
    const int bw = std::max(28, int(fl_width(d.label)) + 18);
    auto *b = new ToolButton(x, kMenuH + 5, bw, kToolH - 11, d.label);
    b->labelsize(12);
    b->labelfont(FL_HELVETICA);
    b->tooltip(d.tip);
    b->callback(cb_fmt, reinterpret_cast<void *>(static_cast<intptr_t>(d.fmt)));
    b->clear_visible_focus();
    tools_.push_back(b);
    x += bw + 3;
  }
}

void AppWindow::restyle_toolbar() {
  const mdpad::UiColors c = mdpad::ui_colors(dark_);
  if (toolbar_) toolbar_->color(c.panel);
  if (toolbar_line_) toolbar_line_->color(c.line);
  for (Fl_Button *b : tools_) {
    b->color(c.panel);
    b->labelcolor(c.text);
    static_cast<ToolButton *>(b)->hover_color(dark_ ? mdpad::fl_rgb(0x303640) : mdpad::fl_rgb(0xE8EBEF));
  }
}

void AppWindow::build_menu() {
  menu_->clear();

  menu_->add("&文件/&新建", FL_COMMAND + 'n', cb_new, this);
  menu_->add("&文件/&打开…", FL_COMMAND + 'o', cb_open, this);
  for (size_t i = 0; i < recent_.size(); ++i) {
    char label[600];
    std::snprintf(label, sizeof label, "&文件/%d  %s", int(i + 1),
                  menu_safe(mdpad::file_name(recent_[i])).c_str());
    menu_->add(label, 0, cb_recent, reinterpret_cast<void *>(static_cast<intptr_t>(i) + 1));
  }
  menu_->add("&文件/&保存", FL_COMMAND + 's', cb_save, this);
  menu_->add("&文件/另存为…", FL_COMMAND + FL_SHIFT + 's', cb_save_as, this);
  menu_->add("&文件/关闭标签页", FL_COMMAND + 'w', cb_close_tab, this);
  menu_->add("&文件/重新加载", FL_F + 5, cb_reload, this);
  {
    // 打开文件所在目录（资源管理器里选中该文件）、复制文件路径；
    // 未命名/空白标签置灰
    const int idx = menu_->add("&文件/打开文件目录", 0, cb_open_dir, this);
    const int idx2 = menu_->add("&文件/复制文件路径", 0, cb_copy_path, this,
                                FL_MENU_DIVIDER);
    const bool has_file = editor_ && !editor_->path().empty();
    menu_->mode(idx, has_file ? 0 : FL_MENU_INACTIVE);
    menu_->mode(idx2, has_file ? FL_MENU_DIVIDER : FL_MENU_DIVIDER | FL_MENU_INACTIVE);
  }
  idx_autosave_ = menu_->add("&文件/自动保存", 0, cb_autosave, this, FL_MENU_TOGGLE);
  menu_->add("&文件/导出 HTML…", FL_COMMAND + FL_SHIFT + 'e', cb_export_html, this);
  menu_->add("&文件/打印预览…", FL_COMMAND + FL_SHIFT + 'p', cb_preview, this);
  menu_->add("&文件/导出 PDF…", FL_COMMAND + 'p', cb_export_pdf, this, FL_MENU_DIVIDER);
  menu_->add("&文件/退出", FL_COMMAND + 'q', cb_quit, this, FL_MENU_DIVIDER);

  menu_->add("&编辑/撤销", FL_COMMAND + 'z', cb_undo, this);
  menu_->add("&编辑/重做", FL_COMMAND + 'y', cb_redo, this);
  menu_->add("&编辑/剪切", FL_COMMAND + 'x', cb_cut, this, FL_MENU_DIVIDER);
  menu_->add("&编辑/复制", FL_COMMAND + 'c', cb_copy, this);
  menu_->add("&编辑/复制无格式文本", FL_COMMAND + FL_SHIFT + 'c', cb_copy_plain,
             this);
  menu_->add("&编辑/粘贴", FL_COMMAND + 'v', cb_paste, this, FL_MENU_DIVIDER);
  menu_->add("&编辑/全选", FL_COMMAND + 'a', cb_select_all, this);
  menu_->add("&编辑/复制为 HTML", 0, cb_copy_html, this);
  menu_->add("&编辑/插入图片…", 0, cb_insert_image, this);
  menu_->add("&编辑/查找", FL_COMMAND + 'f', cb_find_bar, this, FL_MENU_DIVIDER);
  menu_->add("&编辑/替换", FL_COMMAND + 'h', cb_replace_bar, this);

  auto addf = [this](const char *label, int shortcut, Fmt f, int flags = 0) {
    menu_->add(label, shortcut, cb_fmt,
               reinterpret_cast<void *>(static_cast<intptr_t>(f)), flags);
  };
  addf("&格式/粗体", FL_COMMAND + 'b', Fmt::Bold);
  addf("&格式/斜体", FL_COMMAND + 'i', Fmt::Italic);
  addf("&格式/删除线", FL_COMMAND + FL_SHIFT + 'x', Fmt::Strike);
  addf("&格式/行内代码", FL_COMMAND + '`', Fmt::InlineCode);
  addf("&格式/链接", FL_COMMAND + 'k', Fmt::Link);
  addf("&格式/一级标题", FL_COMMAND + '1', Fmt::H1, FL_MENU_DIVIDER);
  addf("&格式/二级标题", FL_COMMAND + '2', Fmt::H2);
  addf("&格式/三级标题", FL_COMMAND + '3', Fmt::H3);
  addf("&格式/四级标题", FL_COMMAND + '4', Fmt::H4);
  addf("&格式/五级标题", FL_COMMAND + '5', Fmt::H5);
  addf("&格式/六级标题", FL_COMMAND + '6', Fmt::H6);
  addf("&格式/正文（清除标记）", FL_COMMAND + '0', Fmt::Plain);
  addf("&格式/无序列表", FL_COMMAND + FL_SHIFT + 'u', Fmt::BulletList, FL_MENU_DIVIDER);
  addf("&格式/有序列表", FL_COMMAND + FL_SHIFT + 'o', Fmt::NumberedList);
  addf("&格式/引用", FL_COMMAND + FL_SHIFT + 'q', Fmt::Quote);
  addf("&格式/代码块", FL_COMMAND + FL_SHIFT + 'c', Fmt::CodeBlock);
  addf("&格式/表格", FL_COMMAND + FL_SHIFT + 't', Fmt::Table);
  addf("&格式/分隔线", FL_COMMAND + FL_SHIFT + 'r', Fmt::Rule);

  idx_sidebar_ = menu_->add("&视图/显示侧栏", FL_F + 9, cb_toggle_sidebar, this, FL_MENU_TOGGLE);
  idx_source_ = menu_->add("&视图/源码模式", FL_COMMAND + '/', cb_toggle_source, this, FL_MENU_TOGGLE);
  idx_reveal_ = menu_->add("&视图/显示源码标记", FL_F + 10, cb_toggle_reveal, this, FL_MENU_TOGGLE);
  idx_typewriter_ = menu_->add("&视图/打字机滚动", FL_F + 11, cb_toggle_typewriter, this, FL_MENU_TOGGLE);
  idx_dark_ = menu_->add("&视图/深色模式", 0, cb_toggle_dark, this, FL_MENU_TOGGLE);
  menu_->add("&视图/放大", FL_COMMAND + '=', cb_zoom_in, this);
  menu_->add("&视图/缩小", FL_COMMAND + '-', cb_zoom_out, this);
  menu_->add("&视图/实际大小", 0, cb_zoom_reset, this);
  // 写作宽度：Typora 式居中窄版心，打印/导出 PDF 的内容宽也用它
  {
    static const char *kLabels[4] = {"&视图/写作宽度/窄 (38em)", "&视图/写作宽度/中 (46em)",
                                     "&视图/写作宽度/宽 (58em)", "&视图/写作宽度/铺满"};
    for (int i = 0; i < 4; ++i)
      idx_write_em_[i] = menu_->add(kLabels[i], 0, cb_write_em,
                                    reinterpret_cast<void *>(static_cast<intptr_t>(i)),
                                    FL_MENU_RADIO);
  }

#ifdef _WIN32
  idx_assoc_ = menu_->add("&帮助/注册默认打开方式", 0, cb_toggle_default_open, this);
  idx_ctxmenu_ = menu_->add("&帮助/注册右键菜单", 0, cb_toggle_ctxmenu, this);
#endif
  menu_->add("&帮助/关于 mdpad", 0, cb_about, this);

  // 勾选状态得在加完之后单独设：add() 带 FL_MENU_VALUE 不生效
  if (idx_sidebar_ >= 0)
    menu_->mode(idx_sidebar_, FL_MENU_TOGGLE | (sidebar_visible_ ? FL_MENU_VALUE : 0));
  if (idx_reveal_ >= 0)
    menu_->mode(idx_reveal_, FL_MENU_TOGGLE | (reveal_ ? FL_MENU_VALUE : 0));
  if (idx_source_ >= 0)
    menu_->mode(idx_source_, FL_MENU_TOGGLE | (source_ ? FL_MENU_VALUE : 0));
  if (idx_typewriter_ >= 0)
    menu_->mode(idx_typewriter_, FL_MENU_TOGGLE | (typewriter_ ? FL_MENU_VALUE : 0));
  if (idx_dark_ >= 0)
    menu_->mode(idx_dark_, FL_MENU_TOGGLE | FL_MENU_DIVIDER | (dark_ ? FL_MENU_VALUE : 0));
  if (idx_autosave_ >= 0)
    menu_->mode(idx_autosave_, FL_MENU_TOGGLE | (autosave_ ? FL_MENU_VALUE : 0));
  apply_write_em();  // 写作宽度档位勾选(idx_write_em_ 刚重建过)
  sync_assoc_menu();  // 文件关联菜单项按注册表实际状态显示注册/撤销

  menu_->redraw();
}

void AppWindow::schedule_menu_rebuild() {
  Fl::remove_timeout(cb_rebuild_menu, this);
  // 在菜单项自己的回调里 clear 菜单会用到已释放的项，挪到下一拍
  Fl::add_timeout(0.05, cb_rebuild_menu, this);
}

void AppWindow::cb_rebuild_menu(void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  self->build_menu();
}

void AppWindow::layout_children() {
  if (!menu_) return;
  const int sw = sidebar_visible_ ? side_w_ : 0;
  const bool find_visible = find_ && find_->visible();
  const int find_h = find_visible ? find_->preferred_height() : 0;
  const int top = kMenuH + kToolH + kTabH + find_h;

  menu_->resize(0, 0, w(), kMenuH);
  if (toolbar_) toolbar_->resize(0, kMenuH, w(), kToolH);
  if (toolbar_line_) toolbar_line_->resize(0, kMenuH + kToolH - 1, w(), 1);
  if (tabbar_) tabbar_->resize(0, kMenuH + kToolH, w(), kTabH);
  if (find_visible) {
    find_->resize(sw, kMenuH + kToolH + kTabH, w() - sw, find_h);
    find_->show();
  }
  if (sidebar_visible_) {
    side_->resize(0, top, side_w_, h() - top - kStatusH);
    side_->show();
  } else {
    side_->hide();
  }
  // 所有 tab 的 pane 都摆在同一个编辑区位置，靠 show/hide 互斥
  for (EditorPane *p : tabs_) p->resize(sw, top, w() - sw, h() - top - kStatusH);
  status_->resize(0, h() - kStatusH, w(), kStatusH);
  init_sizes();
  redraw();
}

void AppWindow::show_find(bool with_replace) {
  if (!find_) return;
  if (find_->replace_mode() != with_replace) find_->set_replace_mode(with_replace);
  find_->set_view(editor_->view());  // 隐藏期间可能切过 tab，打开时对准当前文档
  find_->show();
  layout_children();
  find_->focus_find();
  find_->refind();
}

void AppWindow::dev_find(const char *q, const char *r) {
  show_find(r != nullptr);
  if (find_) find_->set_query(q, r);
}

void AppWindow::hide_find() {
  if (!find_) return;
  find_->hide();
  if (editor_ && editor_->view()) editor_->view()->clear_find();
  layout_children();
  if (editor_ && editor_->view()) editor_->view()->take_focus();
}

void AppWindow::resize(int X, int Y, int W, int H) {
  Fl_Double_Window::resize(X, Y, W, H);
  layout_children();
  // 记一份「最大化之前」的几何：FLTK 的 WM_SIZE 处理里 is_maximized() 先于
  // size() 更新，所以这里 maximize_active() 反映的就是本次 size 之后的状态。
  if (shown() && !maximize_active()) {
    rest_x_ = x();
    rest_y_ = y();
    rest_w_ = w();
    rest_h_ = h();
  }
}

void AppWindow::apply_theme() {
  mdpad::apply_fltk_colors(dark_);
  const mdpad::UiColors c = mdpad::ui_colors(dark_);

  color(c.window);
  menu_->color(c.panel);
  menu_->textcolor(c.text);
  menu_->selection_color(c.accent);
  if (auto *mb = static_cast<MenuBar *>(menu_)) {
    mb->theme_bg = c.panel;
    mb->theme_sel = c.accent;
    mb->theme_textsize = 13;
  }
  restyle_toolbar();
  if (tabbar_) tabbar_->apply_theme(dark_);
  for (EditorPane *p : tabs_) p->apply_theme(dark_, zoom_);
  side_->apply_theme(dark_);
  status_->apply_theme(dark_);
  if (find_) find_->apply_theme(dark_);
  redraw();
}

void AppWindow::update_title() {
  std::string t = "mdpad — ";
  t += editor_->path().empty() ? "未命名" : mdpad::file_name(editor_->path());
  if (editor_->dirty()) t += " *";
  copy_label(t.c_str());
  refresh_tabs();  // 标签标题/脏标记跟着当前状态走
}

void AppWindow::update_status() {
  if (!editor_ || !status_) return;
  pmd::MdView *v = editor_->view();
  const pmd::Document &doc = v->document();

  if (outline_dirty_) {
    outline_dirty_ = false;
    rebuild_outline();
  }

  if (int(doc.source.size()) != stat_size_) {
    stat_size_ = int(doc.source.size());
    const mdpad::TextStats st = mdpad::text_stats(doc.source);
    stat_chars_ = st.chars;
    stat_words_ = st.words;
    stat_lines_ = st.lines;
  }

  const int off = v->caret_offset();
  const int line = doc.line_of_offset(off);
  const int col = mdpad::utf8_count(doc.source.data() + doc.line_begin(line),
                                    off - doc.line_begin(line)) + 1;

  char left[256];
  std::snprintf(left, sizeof left, "第 %d 行, 第 %d 列 · %s 行 · %s 字", line + 1, col,
                mdpad::with_thousands(stat_lines_).c_str(),
                mdpad::with_thousands(stat_chars_).c_str());
  status_->set_left(left);
  status_->set_zoom_pct(int(std::max(10, std::min(26, mdpad::kBaseFontSize + zoom_)) * 100.0 / mdpad::kBaseFontSize + 0.5));

  if (!toast_.empty() && now_sec() < toast_until_) {
    status_->set_right(toast_);
    return;  // 提示优先于常规信息
  }
  toast_.clear();

  std::string right = editor_->codepage();
  right += editor_->eol() == "\r\n" ? " · CRLF" : " · LF";
  if (editor_->bom()) right += " · BOM";
  right += editor_->dirty() ? " · 未保存" : " · 已保存";
  status_->set_right(right);

  // 大纲跟随：按视野顶部换算当前小节。放在这里是因为 update_status 由 tick
  // 每 0.3 秒调一次，滚动、跳转、重建都会顺带把高亮对齐，不用另加回调。
  //
  // 整篇装得下（没有可滚动的余地）时视野顶部一直是第 0 块，高亮会卡在第一个
  // 标题上，这时改看光标所在块——短文档里光标是唯一会动的信号。
  sync_outline_follow();
}

void AppWindow::sync_outline_follow() {
  if (!sidebar_visible_ || !editor_ || !side_) return;
  pmd::MdView *v = editor_->view();
  const int cb = v->caret().block;

  // 光标正停在某个标题上、而且这个标题还在视野里，就以它为准。
  //
  // 这条不是可有可无的补丁：点大纲跳转时，标题上方会留 24px 的呼吸空间，
  // 于是「视野顶部」那几像素还属于上一节——严格按顶部判定的话，点了 3.4、
  // 正文也到了 3.4，高亮却停在前面的 3.3。光标是用户明确的意图，优先信它。
  // 滚远了标题出了视野，这条自然失效，回到按视野顶部跟随。
  if (side_->contains_block(cb) && v->caret_in_view()) {
    side_->set_active_block(cb);
    return;
  }

  // 内容装得下一屏就没有「滚动位置」可言，跟随光标；装不下才跟随视野顶部。
  //
  // 判定必须有迟滞：编辑、折行、缩放都会让内容高度在「刚好一屏」附近来回，
  // 两种取法跟着来回翻，高亮看着就是在乱跳。加 10% 的回差之后，只有明显
  // 变短才切回跟随光标。
  const int content = v->content_height();
  const int view = v->h();
  const bool fits = fits_prev_ ? (content <= view) : (content <= view * 9 / 10);
  fits_prev_ = fits;

  side_->set_active_block(fits ? cb : v->top_visible_block());
}

// ------------------------------------------------------------------ 文件

void AppWindow::rebuild_outline() {
  // 两种模式的「大纲来源」不同：渲染模式看块，源码模式看行首的 #。
  // 行号正好是块下标，所以点大纲跳转那条路径两边通用。
  if (source_)
    side_->rebuild_from_source(editor_->view()->source());
  else
    side_->rebuild(editor_->view()->document());
}

void AppWindow::open_startup() {
  // 启动没带文件：打开 temp 里的欢迎文件（真文件，有路径）。
  // 它就是普通文档：改了就脏、关窗照常提示保存（存回 temp 也无害）。
  // 读不到才退回内置欢迎文本（那个是未命名文档，同样按普通规矩走）。
  const std::string wf = ensure_welcome_file();
  std::string err;
  if (!wf.empty() && editor_->load(wf, &err)) {
    rebuild_outline();
    update_title();
    update_status();
    return;
  }
  editor_->new_document(kWelcome);
  rebuild_outline();
  update_title();
  update_status();
}

void AppWindow::toast(const std::string &msg) {
  toast_ = msg;
  toast_until_ = now_sec() + 3.0;
  update_status();
  redraw();
}

void AppWindow::show_error(const std::string &msg) {
  if (!quiet_) {
    fl_alert("%s", msg.c_str());
    return;
  }
  std::fprintf(stderr, "[error] %s\n", msg.c_str());
  std::fflush(stderr);
}

void AppWindow::open_path(const std::string &path) {
  // 已打开的同路径文件：跳到那个 tab，不重复开
  const int exist = tab_of_path(path);
  if (exist >= 0) {
    switch_to(exist);
    add_recent(path);
    return;
  }
  // 有一个可复用的空白 tab（启动时的未命名文档）：直接 load 进去，别多出一个空 tab；
  // 否则新开 tab——当前文档保持不动
  const int blank = blank_tab();
  if (blank < 0) {
    EditorPane *p = new EditorPane(side_w_, kMenuH + kToolH + kTabH, w() - side_w_,
                                   h() - kMenuH - kToolH - kTabH - kStatusH);
    tabs_.push_back(p);
    cur_ = int(tabs_.size()) - 1;
    editor_ = p;
    setup_pane(p);
    p->show();
  } else if (blank != cur_) {
    switch_to(blank);
  }
  std::string err;
  if (!editor_->load(path, &err)) {
    show_error("打不开这个文件：\n" + path + "\n\n" + err);
    close_tab(cur_);  // 加载失败的 tab 别留着
    return;
  }
  refresh_tabs();
  add_recent(path);
  last_dir_ = mdpad::dir_name(path);
  rebuild_outline();
  update_title();
  update_status();
  schedule_menu_rebuild();
  editor_->view()->take_focus();
}

void AppWindow::new_doc() {
  // Ctrl+N = 新建**空白**文档，每次都开新 tab（VS Code 式，未命名可叠多个）。
  // 之前灌 kWelcome 且复用「未命名且没改过」的 tab——启动时的欢迎 tab 正中
  // 条件，Ctrl+N 把它重置回欢迎页，看起来就是「新建没反应」。
  // 欢迎页只在启动时出现（open_startup），新建不碰它。
  EditorPane *p = new EditorPane(side_w_, kMenuH + kToolH + kTabH, w() - side_w_,
                                 h() - kMenuH - kToolH - kTabH - kStatusH);
  p->new_document("");
  tabs_.push_back(p);
  cur_ = int(tabs_.size()) - 1;
  editor_ = p;
  setup_pane(p);
  p->show();
  if (find_) find_->set_view(editor_->view());  // 无条件重绑（同 switch_to）
  layout_children();
  refresh_tabs();
  rebuild_outline();
  update_title();
  update_status();
  editor_->view()->take_focus();
}

void AppWindow::open_dialog() {
  Fl_Native_File_Chooser fc;
  fc.title("打开 Markdown 文件");
  fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
  fc.filter("Markdown\t*.md\nMarkdown\t*.markdown\n文本文件\t*.txt\n所有文件\t*");
  if (!last_dir_.empty()) fc.directory(last_dir_.c_str());
  if (fc.show() != 0) return;
  open_path(fc.filename());
}

bool AppWindow::save() {
  if (editor_->path().empty()) return save_as();

  std::string err;
  if (!editor_->save(&err)) {
    show_error("保存失败：\n" + err);
    return false;
  }
  add_recent(editor_->path());
  update_title();
  update_status();
  schedule_menu_rebuild();
  return true;
}

bool AppWindow::save_as() {
  Fl_Native_File_Chooser fc;
  fc.title("另存为");
  fc.type(Fl_Native_File_Chooser::BROWSE_SAVE_FILE);
  fc.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM | Fl_Native_File_Chooser::USE_FILTER_EXT);
  fc.filter("Markdown\t*.md\n文本文件\t*.txt\n所有文件\t*");
  if (!last_dir_.empty()) fc.directory(last_dir_.c_str());
  if (!editor_->path().empty()) fc.preset_file(mdpad::file_name(editor_->path()).c_str());
  if (fc.show() != 0) return false;

  std::string path = fc.filename();
  if (path.empty()) return false;

  std::string err;
  if (!editor_->save_as(path, &err)) {
    show_error("保存失败：\n" + err);
    return false;
  }
  last_dir_ = mdpad::dir_name(path);
  add_recent(path);
  update_title();
  update_status();
  schedule_menu_rebuild();
  return true;
}

// ------------------------------------------------------------------ 导出 HTML

namespace {

/// 导出用的样式表。刻意的取舍：
///  - 全部写死在文件里，导出物是**单文件**，换台机器、丢进邮件都能看
///  - 字体走系统栈，不引外部字体；中文字体优先微软雅黑，Windows/macOS 都不难看
///  - 只用浅色：深色是编辑器偏好，不该跟着跑到别人的浏览器里
const char *kExportCss = R"CSS(:root{color-scheme:light}
*{box-sizing:border-box}
body{margin:0;background:#fff;color:#1f2328;
  font:16px/1.75 -apple-system,BlinkMacSystemFont,"Segoe UI","Microsoft YaHei UI","Microsoft YaHei","PingFang SC","Hiragino Sans GB",sans-serif;
  -webkit-font-smoothing:antialiased}
main{max-width:820px;margin:0 auto;padding:44px 24px 88px}
h1,h2,h3,h4,h5,h6{line-height:1.3;margin:1.7em 0 .65em;font-weight:600}
h1{font-size:2em;padding-bottom:.3em;border-bottom:1px solid #e5e8ec}
h2{font-size:1.5em;padding-bottom:.25em;border-bottom:1px solid #eef1f4}
h3{font-size:1.25em}
h4{font-size:1.05em}
p{margin:0 0 1em}
a{color:#0969da;text-decoration:none}
a:hover{text-decoration:underline}
code{background:#f2f4f7;padding:.15em .38em;border-radius:4px;
  font-family:Consolas,"Cascadia Mono","Courier New",monospace;font-size:.9em}
pre{background:#f6f8fa;border:1px solid #eaeef2;border-radius:6px;padding:14px 16px;overflow:auto;margin:0 0 1em}
pre code{background:none;padding:0;font-size:13.5px;line-height:1.6}
blockquote{margin:0 0 1em;padding:.2em 1em;color:#57606a;border-left:4px solid #d0d7de}
blockquote>:last-child{margin-bottom:0}
ul,ol{margin:0 0 1em;padding-left:1.7em}
li{margin:.25em 0}
li.task{list-style:none;margin-left:-1.45em}
li.task input{margin-right:.45em;vertical-align:middle}
table{border-collapse:collapse;margin:0 0 1em;display:block;overflow:auto;max-width:100%}
th,td{border:1px solid #d0d7de;padding:6px 13px}
th{background:#f6f8fa;font-weight:600}
img{max-width:100%;height:auto}
hr{height:0;border:0;border-top:1px solid #d0d7de;margin:2em 0}
mark{background:#fff3b0;color:inherit;padding:0 .1em}
)CSS";

/// HTML 里最少的转义：标题、正文都只有这几个字符有特殊含义
std::string esc_basic(const std::string &s) {
  std::string o;
  o.reserve(s.size() + 8);
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      default: o.push_back(c); break;
    }
  }
  return o;
}

std::string html_page(const std::string &title, const std::string &body) {
  std::string s;
  s.reserve(body.size() + 2048);
  s += "<!DOCTYPE html>\n<html lang=\"zh-CN\">\n<head>\n<meta charset=\"utf-8\">\n";
  s += "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n";
  s += "<title>";
  s += esc_basic(title);
  s += "</title>\n<style>\n";
  s += kExportCss;
  s += "</style>\n</head>\n<body>\n<main>\n";
  s += body;
  s += "</main>\n</body>\n</html>\n";
  return s;
}

}  // namespace

std::string AppWindow::html_body_of(pmd::MdView *v) const {
  // 源码模式下 document() 是「一行一块」的原文切分，直接序列化会得到一堆 <p>，
  // 标记全丢。导出的应该是渲染结果，所以这里按源码重新解析一遍。
  if (source_) {
    const pmd::Document doc = pmd::parse_markdown(v->source());
    return pmd::render_html(doc);
  }
  return pmd::render_html(v->document());
}

bool AppWindow::export_html_to(const std::string &path) {
  if (!editor_ || path.empty()) return false;
  pmd::MdView *v = editor_->view();

  // 标题取文件名（去掉扩展名），导出物的 <title> 才有意义
  std::string base = editor_->path().empty() ? "未命名" : mdpad::file_name(editor_->path());
  const size_t dot = base.find_last_of('.');
  if (dot != std::string::npos) base.resize(dot);

  const std::string page = html_page(base, html_body_of(v));

  FILE *f = std::fopen(path.c_str(), "wb");
  if (!f) {
    show_error("写不了这个文件：\n" + path);
    return false;
  }
  const size_t n = std::fwrite(page.data(), 1, page.size(), f);
  std::fclose(f);
  if (n != page.size()) {
    show_error("写入不完整，磁盘可能满了：\n" + path);
    return false;
  }

  last_dir_ = mdpad::dir_name(path);
  toast("已导出 " + mdpad::file_name(path));
  return true;
}

bool AppWindow::export_html() {
  if (!editor_) return false;

  Fl_Native_File_Chooser fc;
  fc.title("导出 HTML");
  fc.type(Fl_Native_File_Chooser::BROWSE_SAVE_FILE);
  fc.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM | Fl_Native_File_Chooser::USE_FILTER_EXT);
  fc.filter("网页\t*.html\n所有文件\t*");
  if (!last_dir_.empty()) fc.directory(last_dir_.c_str());

  // 预填同名 .html：文章的标题名比「未命名.html」有用得多
  std::string base = editor_->path().empty() ? "未命名" : mdpad::file_name(editor_->path());
  const size_t dot = base.find_last_of('.');
  if (dot != std::string::npos) base.resize(dot);
  fc.preset_file((base + ".html").c_str());

  if (fc.show() != 0) return false;
  return export_html_to(fc.filename());
}

// ------------------------------------------------------------------ 导出 PDF

bool AppWindow::export_pdf() {
  if (!editor_) return false;

  Fl_Native_File_Chooser fc;
  fc.title("导出 PDF");
  fc.type(Fl_Native_File_Chooser::BROWSE_SAVE_FILE);
  fc.options(Fl_Native_File_Chooser::SAVEAS_CONFIRM | Fl_Native_File_Chooser::USE_FILTER_EXT);
  fc.filter("PDF 文档\t*.pdf\n所有文件\t*");
  if (!last_dir_.empty()) fc.directory(last_dir_.c_str());

  // 预填同名 .pdf
  std::string base = editor_->path().empty() ? "未命名" : mdpad::file_name(editor_->path());
  const size_t dot = base.find_last_of('.');
  if (dot != std::string::npos) base.resize(dot);
  fc.preset_file((base + ".pdf").c_str());

  if (fc.show() != 0) return false;

  const std::string path = fc.filename();
  std::string err;
  const int pages = do_export_pdf(path, &err);
  if (pages < 0) {
    show_error("导出 PDF 失败：\n" + err);
    return false;
  }
  last_dir_ = mdpad::dir_name(path);
  toast("已导出 " + mdpad::file_name(path) + "（" + std::to_string(pages) + " 页）");
  return true;
}

#ifdef _WIN32
/// 预览/PDF/打印共用的分页绘制:dev 已 begin_job/begin_document 就绪。
/// dl/dt 是 surface 自身的物理边距(PDF = kPaperMargin;打印机用 margins() 取)。
static int draw_print_pages(Fl_Paged_Device &dev, pmd::MdView *v,
                            const pmd::Theme &tp, const int mm[4], int dl,
                            int dt, std::string *err) {
  const int ml = mdpad::mm2pt(mm[0]), mr = mdpad::mm2pt(mm[1]);
  const int mt = mdpad::mm2pt(mm[2]), mb = mdpad::mm2pt(mm[3]);
  const int avail_w = std::max(200, mdpad::kPaperW - ml - mr);
  const int avail_h = std::max(100, mdpad::kPaperH - mt - mb);

  const int total = v->begin_print(avail_w, tp);
  if (total <= 0) {
    v->end_print();
    if (err) *err = "文档是空的";
    return -1;
  }
  // 分页断点：tops[i] = 第 i 页页顶；断点只落在行边界，不在行中间切
  std::vector<int> tops;
  for (int y0 = 0; y0 < total;) {
    int nx = v->print_next_page(y0, avail_h);
    if (nx < 0) break;  // 剩下的只是底部留白
    if (nx <= y0) nx = y0 + avail_h;  // 单行超页高（巨图）：硬切
    tops.push_back(y0);
    y0 = std::min(nx, total);
  }
  tops.push_back(total);

  const int npages = int(tops.size()) - 1;
  int pages = 0;
  for (int i = 0; i < npages; ++i) {
    const int y0 = tops[size_t(i)], y1 = tops[size_t(i + 1)];
    if (y1 <= y0) continue;
    dev.begin_page();
    dev.set_current();
    // 控件画在自己的屏幕坐标里；origin 把「正文左缘 / 内容顶」平移到
    // 纸张版心处（printable rect 相对纸张内缩 dl，先减掉）
    dev.origin(ml - dl - tp.margin - v->x(), mt - dt - v->y());
    v->draw_print_page(y0, y1 - y0);
    // 页码：内容顶映射到页 kMy，底部页码区里居中
    char buf[48];
    std::snprintf(buf, sizeof buf, "- %d / %d -", i + 1, npages);
    fl_font(FL_HELVETICA, 9);
    fl_color(mdpad::fl_rgb(0x8A8F98));
    fl_draw(buf, v->x() + tp.margin, v->y() + avail_h + 14, avail_w, 0, FL_ALIGN_CENTER);
    dev.end_page();
    ++pages;
  }
  v->end_print();
  return pages;
}
#endif

int AppWindow::do_export_pdf(const std::string &path, std::string *err) {
  if (!editor_ || path.empty()) {
    if (err) *err = "没有可导出的文档";
    return -1;
  }
  pmd::MdView *v = editor_->view();
#ifdef _WIN32
  // Windows 上走系统自带的 Microsoft Print to PDF（GDI 打印驱动），零外部依赖
  Fl_PDF_File_Surface pdf;
  char *perr = nullptr;
  if (pdf.begin_document(path.c_str(), Fl_Paged_Device::A4, Fl_Paged_Device::PORTRAIT,
                         &perr) != 0) {
    if (err)
      *err = (perr && *perr) ? perr : "需要 Windows 10+ 自带的 Microsoft Print to PDF";
    delete[] perr;
    return -1;
  }
  // 版面常数与预览共用（Preview.h），按纸张坐标定义：页边距用户可调
  // （毫米，存 print_mm_），printable rect 相对纸张内缩 kPaperMargin
  const pmd::Theme tp =
      mdpad::theme_for(false, mdpad::content_size_delta(print_zoom_, zoom_));
  const int pages =
      draw_print_pages(pdf, v, tp, print_mm_, mdpad::kPaperMargin,
                       mdpad::kPaperMargin, err);
  pdf.end_job();
  return pages;
#else
  (void)v;
  if (err) *err = "此平台暂不支持导出 PDF";
  return -1;
#endif
}

int AppWindow::do_print(std::string *err) {
  if (!editor_) {
    if (err) *err = "没有可打印的文档";
    return -1;
  }
#ifdef _WIN32
  pmd::MdView *v = editor_->view();
  const pmd::Theme tp =
      mdpad::theme_for(false, mdpad::content_size_delta(print_zoom_, zoom_));
  // 先排一次版确认有内容,再弹系统打印对话框(空文档不打扰用户)
  Fl_Printer printer;
  char *perr = nullptr;
  const int rc = printer.begin_job(0, nullptr, nullptr, &perr);
  if (rc != 0) {
    delete[] perr;
    if (rc == 1) return 0;  // 用户在打印对话框点了取消
    if (err) *err = (perr && *perr) ? perr : "无法开始打印任务";
    return -1;
  }
  int dl = 0, dt = 0, dr = 0, db = 0;
  printer.margins(&dl, &dt, &dr, &db);  // 驱动物理边距,origin 里减掉
  const int pages = draw_print_pages(printer, v, tp, print_mm_, dl, dt, err);
  printer.end_job();
  if (pages > 0)
    toast("已发送到打印机(" + std::to_string(pages) + " 页)");
  else if (pages < 0)
    show_error("打印失败:\n" + (err && !err->empty() ? *err : "未知错误"));
  return pages;
#else
  if (err) *err = "此平台暂不支持打印";
  return -1;
#endif
}

bool AppWindow::dev_export_pdf(const std::string &path) {
  std::string err;
  const int pages = do_export_pdf(path, &err);
  if (pages < 0) {
    std::fprintf(stderr, "[pdf] failed: %s\n", err.c_str());
    std::fflush(stderr);
    return false;
  }
  std::fprintf(stderr, "[pdf] %d pages -> %s\n", pages, path.c_str());
  std::fflush(stderr);
  return true;
}

void AppWindow::cb_export_pdf(Fl_Widget *, void *v) {
  // 跳转到打印预览:所见即所得,版面/页边距/缩放共享,导出按钮在预览里
  static_cast<AppWindow *>(v)->show_preview();
}

// ------------------------------------------------------------------ 打印预览

void AppWindow::show_preview() {
  if (!editor_) return;
  if (!preview_) preview_ = new PreviewWindow(this);
  preview_->open();
}

void AppWindow::cb_preview(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->show_preview();
}

void AppWindow::copy_html() {
  if (!editor_) return;
  const std::string body = html_body_of(editor_->view());
  Fl::copy(body.c_str(), int(body.size()), 1);
  toast("HTML 已复制到剪贴板");
}

void AppWindow::cb_export_html(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->export_html();
}

void AppWindow::cb_copy_html(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->copy_html();
}

/// 复制无格式文本：选区的渲染文本（不含 Markdown 标记）。
/// 无选区时不动剪贴板，只提示。
void AppWindow::copy_plain() {
  if (!editor_) return;
  const std::string text = editor_->view()->selection_text();
  if (text.empty()) {
    toast("没有选中的文字");
    return;
  }
  Fl::copy(text.c_str(), int(text.size()), 0);
  Fl::copy(text.c_str(), int(text.size()), 1);
  toast("已按纯文本复制");
}

void AppWindow::cb_copy_plain(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->copy_plain();
}

void AppWindow::cb_insert_image(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  Fl_Native_File_Chooser fc;
  fc.title("插入图片");
  fc.type(Fl_Native_File_Chooser::BROWSE_FILE);
  fc.filter("图片\t*.png\n图片\t*.jpg\n图片\t*.jpeg\n图片\t*.gif\n图片\t*.webp\n图片\t*.bmp\n"
            "所有文件\t*");
  if (!self->last_dir_.empty()) fc.directory(self->last_dir_.c_str());
  if (fc.show() != 0) return;
  self->insert_image_file(fc.filename());
}

void AppWindow::add_recent(const std::string &path) {
  if (path.empty()) return;
  recent_.erase(std::remove(recent_.begin(), recent_.end(), path), recent_.end());
  recent_.insert(recent_.begin(), path);
  if (recent_.size() > 8) recent_.resize(8);
}

void AppWindow::pick_recent(int index) {
  if (index < 1 || size_t(index) > recent_.size()) return;
  open_path(recent_[size_t(index - 1)]);
}

/// 在资源管理器里打开文件所在目录并选中文件。
/// explorer /select 只认反斜杠路径，宽字符要单独转。
void AppWindow::open_containing_dir(const std::string &p) {
  if (p.empty()) return;
#ifdef _WIN32
  std::string win = p;
  for (char &ch : win)
    if (ch == '/') ch = '\\';
  const unsigned n = fl_utf8toUtf16(win.c_str(), unsigned(win.size()), nullptr, 0);
  std::vector<unsigned short> w(n ? n : 1);
  fl_utf8toUtf16(win.c_str(), unsigned(win.size()), w.data(), n ? n : 1);
  std::vector<wchar_t> wfile(n + 1, L'\0');
  for (unsigned i = 0; i < n; ++i) wfile[i] = wchar_t(w[i]);
  const std::wstring param = L"/select,\"" + std::wstring(wfile.data()) + L"\"";
  ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
#endif
}

void AppWindow::cb_open_dir(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  if (self->editor_) self->open_containing_dir(self->editor_->path());
}

void AppWindow::copy_file_path(EditorPane *p) {
  if (!p || p->path().empty()) return;
  Fl::copy(p->path().c_str(), int(p->path().size()), 1);
  toast("文件路径已复制");
}

void AppWindow::cb_copy_path(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  self->copy_file_path(self->editor_);
}

void AppWindow::reload_file() {
  const std::string p = editor_->path();
  if (p.empty()) {
    toast("当前文档还没有保存过，没有可重新加载的文件");
    return;
  }
  if (editor_->dirty() && !quiet_) {
    // 无人值守会话（quiet）没有用户可问，视为已确认——自检也走这条路
    if (fl_choice("「%s」有未保存的修改，重新加载会丢弃这些修改。", "取消", "重新加载",
                  nullptr, mdpad::file_name(p).c_str()) != 1)
      return;
  }
  std::string err;
  if (!editor_->load(p, &err, true /* keep_view：保住滚动位置和光标 */)) {
    show_error("重新加载失败：\n" + p + "\n\n" + err);
    return;
  }
  rebuild_outline();
  update_title();
  update_status();
  editor_->view()->take_focus();
  toast("已从磁盘重新加载");
}

void AppWindow::cb_reload(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->reload_file();
}

void AppWindow::reload_tab(int idx) {
  if (idx < 0 || idx >= int(tabs_.size())) return;
  EditorPane *p = tabs_[size_t(idx)];
  const std::string path = p->path();
  if (path.empty()) {
    toast("当前文档还没有保存过，没有可重新加载的文件");
    return;
  }
  if (p->dirty() && !quiet_) {
    // 无人值守会话（quiet）没有用户可问，视为已确认——自检也走这条路
    if (fl_choice("「%s」有未保存的修改，重新加载会丢弃这些修改。", "取消", "重新加载",
                  nullptr, mdpad::file_name(path).c_str()) != 1)
      return;
  }
  std::string err;
  if (!p->load(path, &err, true /* keep_view：保住滚动位置和光标 */)) {
    show_error("重新加载失败：\n" + path + "\n\n" + err);
    return;
  }
  refresh_tabs();  // 脏标记随重载清零
  if (p == editor_) {
    rebuild_outline();
    update_title();
    update_status();
    editor_->view()->take_focus();
    toast("已从磁盘重新加载");
  }
}

void AppWindow::show_tab_menu(int idx) {
  if (idx < 0 || idx >= int(tabs_.size())) return;
  EditorPane *p = tabs_[size_t(idx)];
  const bool has_file = !p->path().empty();

  enum { TReload = 1, TOpenDir, TCopyPath, TClose };
  struct Entry {
    int act;
    const char *label;
    bool en;
    bool div_after;
  };
  const Entry defs[] = {
      {TReload, "刷新", has_file, false},
      {TOpenDir, "打开文件目录", has_file, false},
      {TCopyPath, "复制文件路径", has_file, true},
      {TClose, "关闭标签页", true, false},
  };

  // popup 返回前这些得活着：label 指向 labels，items 在栈上
  std::vector<std::string> labels;
  labels.reserve(std::size(defs));
  std::vector<Fl_Menu_Item> items;
  items.reserve(std::size(defs) + 1);
  for (const Entry &de : defs) {
    labels.push_back(de.label);
    Fl_Menu_Item mi;
    std::memset(&mi, 0, sizeof mi);
    mi.text = labels.back().c_str();
    mi.flags = de.en ? 0 : FL_MENU_INACTIVE;
    if (de.div_after) mi.flags |= FL_MENU_DIVIDER;
    mi.user_data_ = reinterpret_cast<void *>(static_cast<intptr_t>(de.act));
    items.push_back(mi);
  }
  Fl_Menu_Item term;
  std::memset(&term, 0, sizeof term);
  items.push_back(term);

  const Fl_Menu_Item *picked =
      items.data()->popup(Fl::event_x(), Fl::event_y());
  if (!picked) return;  // 点了菜单外面
  switch (int(reinterpret_cast<intptr_t>(picked->user_data_))) {
    case TReload: reload_tab(idx); break;
    case TOpenDir: open_containing_dir(p->path()); break;
    case TCopyPath: copy_file_path(p); break;
    case TClose: close_tab(idx); break;
    default: break;
  }
}

/// 在首/末两个标题块之间反复跳转，每轮处理几帧事件后再回读滚动位置。
/// 用户报告：大纲连点几次「有概率闪一下又回去」——若有后续事件把滚动
/// 拉回去，这里就能看到 scroll 在事件处理后漂移。
bool AppWindow::dev_outline_spam(int rounds) {
  if (!editor_) return false;
  pmd::MdView *v = editor_->view();
  const pmd::Document &doc = v->document();
  std::vector<int> heads;
  for (size_t i = 0; i < doc.blocks.size(); ++i)
    if (doc.blocks[size_t(i)].kind == pmd::BlockKind::Heading)
      heads.push_back(int(i));
  if (heads.size() < 2) {
    std::fprintf(stderr, "[spam] fewer than 2 headings\n");
    return false;
  }
  const int a = heads.front(), b = heads.back();
  // 找一个最长的段落：reveal 展开源码标记（**、](url) 等）会让它折行变多、
  // 块变高——从它跳走时收起的量最大，目标标题的 y 平移最明显。
  // 不构造这种布局漂移的话，标题↔标题的压测永远测不出回弹（标题不折行）。
  int para = -1, para_len = 0;
  for (size_t i = 0; i < doc.blocks.size(); ++i) {
    const pmd::Block &bl = doc.blocks[i];
    if (bl.kind != pmd::BlockKind::Paragraph || bl.ghost) continue;
    const int len = int(pmd::block_plain_text(bl).size());
    if (len > para_len) {
      para_len = len;
      para = int(i);
    }
  }
  std::fprintf(stderr, "[spam] A=blk%d B=blk%d para=blk%d(%d 字) rounds=%d\n", a, b, para,
               para_len, rounds);
  bool ok = true;
  for (int r = 0; r < rounds; ++r) {
    goto_block(para);  // 让段落带上展开的标记
    const int sp = v->scroll_position();
    for (int k = 0; k < 3; ++k) {
      Fl::wait(0.02);
      Fl::check();
    }
    goto_block(a);  // 段落收起、目标标题的 y 平移——旧实现在这里回弹
    const int sa = v->scroll_position();
    for (int k = 0; k < 3; ++k) {
      Fl::wait(0.02);
      Fl::check();
    }
    const int sa2 = v->scroll_position();
    goto_block(b);
    const int sb = v->scroll_position();
    for (int k = 0; k < 3; ++k) {
      Fl::wait(0.02);
      Fl::check();
    }
    const int sb2 = v->scroll_position();
    // scroll_to_caret 的 margin 修正允许几像素
    if (std::abs(sa2 - sa) > 3 || std::abs(sb2 - sb) > 3) {
      std::fprintf(stderr, "[spam] round %d drift: A %d->%d  B %d->%d\n", r, sa, sa2,
                   sb, sb2);
      ok = false;
    }
    (void)sp;
  }
  std::fprintf(stderr, "[spam] %s\n", ok ? "no drift" : "DRIFT DETECTED");
  return ok;
}

/// 精确复现用户的操作序列：「光标停在步骤 6（源码标记展开），点步骤 4」。
/// 报告每一步之后 caret / 滚动 / 大纲高亮 / 视野顶部块，任何一步被拉回都能看到。
bool AppWindow::dev_outline_repro() {
  if (!editor_ || !side_) return false;
  pmd::MdView *v = editor_->view();
  const pmd::Document &doc = v->document();

  // 找「步骤 4」和「步骤 6」两个标题：渲染模式扫 Heading 块，源码模式扫行
  // （源码模式一行一块，行号就是块下标，与 rebuild_from_source 一致）
  int b4 = -1, b6 = -1;
  if (source_) {
    const std::string src = v->source();
    int line = 0;
    size_t pos = 0;
    while (pos <= src.size()) {
      const size_t nl = src.find('\n', pos);
      const size_t end = nl == std::string::npos ? src.size() : nl;
      const std::string ln = src.substr(pos, end - pos);
      if (ln.find("### 步骤 4") != std::string::npos) b4 = line;
      if (ln.find("### 步骤 6") != std::string::npos) b6 = line;
      if (nl == std::string::npos) break;
      pos = nl + 1;
      ++line;
    }
  } else {
    for (size_t i = 0; i < doc.blocks.size(); ++i) {
      const pmd::Block &bl = doc.blocks[i];
      if (bl.kind != pmd::BlockKind::Heading) continue;
      const std::string t = pmd::block_plain_text(bl);
      if (t.find("步骤 4") != std::string::npos) b4 = int(i);
      if (t.find("步骤 6") != std::string::npos) b6 = int(i);
    }
  }
  if (b4 < 0 || b6 < 0) {
    std::fprintf(stderr, "[repro] headings not found (b4=%d b6=%d)\n", b4, b6);
    return false;
  }
  std::fprintf(stderr, "[repro] 步骤4=blk%d 步骤6=blk%d\n", b4, b6);

  // 用户的窗口比压测默认的小（截图约 720x450）：侧栏可见行少，列表更可能滚动
  resize(60, 40, 720, 450);
  Fl::wait(0.05);
  Fl::check();

  auto report = [&](const char *tag) {
    int px = 0, py = 0;
    const int cb = v->caret().block;
    v->pos_to_xy(pmd::MdPos(cb, 0), &px, &py);
    std::fprintf(stderr,
                 "[repro] %-14s caret=blk%d(y=%d) scroll=%d top_blk=%d outline=%d\n",
                 tag, cb, py, v->scroll_position(), v->top_visible_block(),
                 side_->active_block());
  };

  // 1) 光标先停在步骤 6（对应用户的初始状态，标记展开在步骤 6 上）
  goto_block(b6);
  report("goto 步骤6");
  for (int k = 0; k < 25; ++k) {
    Fl::wait(0.02);
    Fl::check();
  }
  report("after tick");

  // 2) 点步骤 4（直调等价路径）
  goto_block(b4);
  report("goto 步骤4");
  for (int k = 0; k < 25; ++k) {
    Fl::wait(0.02);
    Fl::check();
  }
  report("after tick");

  // 3) 再来一遍（用户「多点几次」）
  goto_block(b6);
  report("goto 步骤6");
  for (int k = 0; k < 25; ++k) {
    Fl::wait(0.02);
    Fl::check();
  }
  goto_block(b4);
  report("goto 步骤4");
  for (int k = 0; k < 25; ++k) {
    Fl::wait(0.02);
    Fl::check();
  }
  report("final");

  const bool direct_ok = v->caret().block == b4;
  std::fprintf(stderr, "[repro] %s\n",
               direct_ok ? "caret ends at 步骤4 (ok)" : "CARET NOT AT 步骤4");

#ifdef _WIN32
  // 用户反馈「不是必现」——真实点击交替打 60 次，快慢节奏混合，抓概率性失败。
  void dev_click_at(int sx, int sy);  // 定义在本函数之后
  int list_top = 0;
  {
    int b = -1, sx = 0, sy = 0;
    if (side_->dev_row_info(2, &b, &sx, &sy)) {
      dev_click_at(sx, sy);
      for (int k = 0; k < 10; ++k) {
        Fl::wait(0.02);
        Fl::check();
      }
      const int pr = side_->dev_value_row();
      if (pr > 0) list_top = sy - (pr - 1) * 17 - 8;
    }
  }
  int r4 = 0, r6 = 0;
  for (int row = 1; row <= 20; ++row) {
    int b = -1, sx = 0, sy = 0;
    if (!side_->dev_row_info(row, &b, &sx, &sy)) break;
    if (b == b4) r4 = row;
    if (b == b6) r6 = row;
  }
  std::fprintf(stderr, "[repro] click rows: 步骤6=row%d 步骤4=row%d\n", r6, r4);
  int bad = 0, total = 0;
  std::srand(unsigned(std::time(nullptr)));
  for (int i = 0; i < 80; ++i) {
    // 随机挑一行（1..可见行数内），偶尔重复点同一行
    const int row = 1 + std::rand() % 10;
    const int want_row = row;
    int want_blk = -1, sx = 0, sy = 0;
    if (!side_->dev_row_info(want_row, &want_blk, &sx, &sy)) continue;
    sy = list_top + (want_row - 1) * 17 + 8;
    dev_click_at(sx, sy);
    // 节奏混合：有的点击只等 2 帧（下次点击马上就来），有的等足 12 帧
    const int frames = (i % 3 == 0) ? 2 : 12;
    for (int k = 0; k < frames; ++k) {
      Fl::wait(0.02);
      Fl::check();
    }
    const int picked_row = side_->dev_value_row();
    const int got = v->caret().block;
    int expect = want_blk;
    int ex = 0, ey = 0;
    if (!side_->dev_row_info(picked_row, &expect, nullptr, nullptr)) expect = -1;
    // scroll 稳定性：caret 在目标行时，滚动应该停在「目标块顶-24」附近，
    // 之后不许被拉回——caret 不动而视口弹回去，体感就是「闪一下又回去了」
    int want_scroll = v->scroll_position();
    if (expect >= 0 && v->pos_to_xy(pmd::MdPos(expect, 0), &ex, &ey))
      want_scroll = ey > 24 ? ey - 24 : 0;
    const int after_scroll = v->scroll_position();
    if (got != expect) {
      std::fprintf(stderr,
                   "[repro] click %d row %d: picked_row=%d expect blk%d got blk%d "
                   "scroll=%d\n",
                   i, want_row, picked_row, expect, got, after_scroll);
      ++bad;
    }
    ++total;
    // 再等几帧看「跳过去又被拉回」（caret 与 scroll 都查）
    for (int k = 0; k < 10; ++k) {
      Fl::wait(0.02);
      Fl::check();
    }
    if (side_->dev_value_row() == picked_row && got != expect) {
      std::fprintf(stderr, "[repro] click %d STILL WRONG: picked_row=%d caret=blk%d\n",
                   i, picked_row, v->caret().block);
      ++bad;
    }
    if (std::abs(v->scroll_position() - after_scroll) > 3 ||
        std::abs(v->scroll_position() - want_scroll) > 40) {
      std::fprintf(stderr,
                   "[repro] click %d SCROLL DRIFT: after=%d now=%d want=%d\n", i,
                   after_scroll, v->scroll_position(), want_scroll);
      ++bad;
    }
  }
  std::fprintf(stderr, "[repro] real clicks: %d/%d failed\n", bad, total);

  // 滚轮浏览场景：用户是「用滚轮滚到步骤 6 附近」而不是点大纲过去的——
  // caret 不在标题上、reveal 状态不同。滚轮滚到后部再点大纲「步骤 4」。
  bool wheel_ok = true;
  {
    int b = -1, sx = 0, sy = 0;
    if (side_->dev_row_info(r4 > 0 ? r4 : 7, &b, &sx, &sy)) {
      const int row_y = list_top + (r4 - 1) * 17 + 8;
      int wheel_bad = 0;
      for (int t = 0; t < 20; ++t) {
        // 鼠标挪到正文中部，滚轮向下滚（每格 3 个 delta，滚到文档后部）
        INPUT in[6];
        std::memset(in, 0, sizeof in);
        const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int cx = vx + (vw - vx) / 2, cy = vy + (vh - vy) / 2;
        in[0].type = INPUT_MOUSE;
        in[0].mi.dwFlags =
            MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        in[0].mi.dx = LONG((cx - vx) * 65535.0 / (vw - 1));
        in[0].mi.dy = LONG((cy - vy) * 65535.0 / (vh - 1));
        for (int g = 0; g < 4; ++g) {
          in[1 + g].type = INPUT_MOUSE;
          in[1 + g].mi.dwFlags = MOUSEEVENTF_WHEEL;
          in[1 + g].mi.mouseData = -120 * 3;  // 向下 3 格
        }
        SendInput(5, in, sizeof(INPUT));
        for (int k = 0; k < 6; ++k) {
          Fl::wait(0.02);
          Fl::check();
        }
        // 点「步骤 4」
        dev_click_at(sx, row_y);
        for (int k = 0; k < 12; ++k) {
          Fl::wait(0.02);
          Fl::check();
        }
        const int got = v->caret().block;
        if (got != b4) {
          std::fprintf(stderr,
                       "[repro] wheel+%d: caret=blk%d want blk%d scroll=%d\n", t, got,
                       b4, v->scroll_position());
          ++wheel_bad;
        }
        for (int k = 0; k < 10; ++k) {
          Fl::wait(0.02);
          Fl::check();
        }
        if (v->caret().block != b4) {
          std::fprintf(stderr, "[repro] wheel+%d BOUNCED: caret=blk%d\n", t,
                       v->caret().block);
          ++wheel_bad;
        }
      }
      std::fprintf(stderr, "[repro] wheel+click: %d/20 failed\n", wheel_bad);
      wheel_ok = wheel_bad == 0;
    }
  }

  return direct_ok && bad == 0 && wheel_ok;
#else
  return direct_ok;
#endif
}

#ifdef _WIN32
/// 把鼠标挪到屏幕坐标并真实按下/抬起左键。
void dev_click_at(int sx, int sy) {  INPUT in[3];
  std::memset(in, 0, sizeof in);
  const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
  const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
  const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
  const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
  in[0].type = INPUT_MOUSE;
  in[0].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
  in[0].mi.dx = LONG((sx - vx) * 65535.0 / (vw - 1));
  in[0].mi.dy = LONG((sy - vy) * 65535.0 / (vh - 1));
  in[1].type = INPUT_MOUSE;
  in[1].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
  in[2].type = INPUT_MOUSE;
  in[2].mi.dwFlags = MOUSEEVENTF_LEFTUP;
  SendInput(3, in, sizeof(INPUT));
}
#endif

/// 真实鼠标点击侧栏条目（SendInput），走完整事件路径：
/// FL_PUSH → browser 选中/抢焦点 → FL_RELEASE → 回调 → goto_block → 视图抢回焦点。
/// 每次点击后校验：滚动是否落到该条目对应的位置、随后是否被拉回。
bool AppWindow::dev_click_spam(int rounds) {
  if (!side_ || !editor_) return false;
  pmd::MdView *v = editor_->view();
#ifdef _WIN32
  const int rows[] = {2, 5, 8, 5, 2, 8};
  const int nrows = int(sizeof rows / sizeof rows[0]);
  const int item_h = 17;  // textsize 13 + 2 + linespacing 2

  // 校准：点一次 y=200，用「实际命中的行」反推列表顶端的真实屏幕坐标。
  // 估算式与实现式的差是个常数（组件层级/边框），量一次就够。
  int list_top = 200 - (2 - 1) * item_h - item_h / 2;
  {
    int b = -1, sx = 0, sy = 0;
    if (side_->dev_row_info(2, &b, &sx, &sy)) {
      dev_click_at(sx, sy);
      for (int k = 0; k < 10; ++k) {
        Fl::wait(0.02);
        Fl::check();
      }
      const int pr = side_->dev_value_row();
      if (pr > 0) list_top = sy - (pr - 1) * item_h - item_h / 2;
      std::fprintf(stderr, "[click] calibrate: clicked row2 -> picked row %d, "
                           "list_top=%d\n",
                   pr, list_top);
    }
  }

  bool ok = true;
  for (int r = 0; r < rounds; ++r) {
    for (int i = 0; i < nrows; ++i) {
      int blk = -1, sx = 0, sy = 0;
      if (!side_->dev_row_info(rows[i], &blk, &sx, &sy)) continue;
      // 用校准后的列表顶端重算屏幕 y
      sy = list_top + (rows[i] - 1) * item_h + item_h / 2;
      const int before = v->scroll_position();
      dev_click_at(sx, sy);
      for (int k = 0; k < 12; ++k) {
        Fl::wait(0.02);
        Fl::check();
      }
      const int after = v->scroll_position();
      const int picked_row = side_->dev_value_row();
      const int picked = side_->active_block();
      int px = 0, py = 0;
      int want = before;
      if (v->pos_to_xy(pmd::MdPos(picked >= 0 ? picked : blk, 0), &px, &py))
        want = py > 24 ? py - 24 : 0;
      const int late = v->scroll_position();
      if (picked_row != rows[i] || picked != blk || std::abs(after - want) > 40 ||
          std::abs(late - after) > 3) {
        std::fprintf(stderr,
                     "[click] round %d row %d target blk %d picked row %d blk %d: "
                     "before=%d want=%d after=%d late=%d\n",
                     r, rows[i], blk, picked_row, picked, before, want, after,
                     late);
        ok = false;
      }
    }

    // 双击同一行：两次 <200ms 的点击，FLTK 会当作 double-click
    {
      int blk = -1, sx = 0, sy = 0;
      if (side_->dev_row_info(5, &blk, &sx, &sy)) {
        sy = list_top + 4 * item_h + item_h / 2;
        dev_click_at(sx, sy);
        Sleep(120);
        dev_click_at(sx, sy);
        for (int k = 0; k < 12; ++k) {
          Fl::wait(0.02);
          Fl::check();
        }
        const int picked = side_->active_block();
        int px = 0, py = 0;
        int want = v->scroll_position();
        if (picked >= 0 && v->pos_to_xy(pmd::MdPos(picked, 0), &px, &py))
          want = py > 24 ? py - 24 : 0;
        if (picked != blk || v->scroll_position() != want) {
          std::fprintf(stderr, "[click] round %d dblclick: picked blk %d want=%d got=%d\n",
                       r, picked, want, v->scroll_position());
          ok = false;
        }
      }
    }

    // 快速连点：80ms 一次交替点两行，比常规点击快得多
    for (int i = 0; i < 6; ++i) {
      int blk = -1, sx = 0, sy = 0;
      const int row = i % 2 ? 5 : 2;
      if (!side_->dev_row_info(row, &blk, &sx, &sy)) continue;
      sy = list_top + (row - 1) * item_h + item_h / 2;
      dev_click_at(sx, sy);
      for (int k = 0; k < 3; ++k) {
        Fl::wait(0.02);
        Fl::check();
      }
    }
    for (int k = 0; k < 12; ++k) {
      Fl::wait(0.02);
      Fl::check();
    }
    const int picked_row = side_->dev_value_row();
    const int picked = side_->active_block();
    int px = 0, py = 0;
    int want = v->scroll_position();
    if (picked >= 0 && v->pos_to_xy(pmd::MdPos(picked, 0), &px, &py))
      want = py > 24 ? py - 24 : 0;
    const int late = v->scroll_position();
    if (picked < 0 || std::abs(late - want) > 40 || late != want) {
      std::fprintf(stderr,
                   "[click] round %d rapid: picked row %d blk %d want=%d final=%d\n", r,
                   picked_row, picked, want, late);
      ok = false;
    }
  }
  std::fprintf(stderr, "[click] %s\n", ok ? "all good" : "FAILURES DETECTED");
  return ok;
#else
  (void)rounds;
  std::fprintf(stderr, "[click] not supported on this platform\n");
  return false;
#endif
}

void AppWindow::quit() {
  // 逐个 tab 确认：有改动先切过去（用户能看到上下文）再询问
  for (size_t i = 0; i < tabs_.size(); ++i) {
    if (!tabs_[i]->dirty()) continue;
    switch_to(int(i));
    if (!maybe_save_pane(tabs_[i])) return;  // 用户取消 → 不退出
  }
  save_prefs();
  hide();
}

// ------------------------------------------------------------------ 记忆

void AppWindow::load_prefs() {
  char *dir = nullptr;
  if (prefs_.get("last_dir", dir, "") != 0 && dir) last_dir_ = dir;
  if (dir) std::free(dir);

  // 固定 8 槽恢复，空槽跳过；旧版的 recent_count 不再读（会被空会话清掉，已废弃）
  recent_.clear();
  for (int i = 0; i < 8; ++i) {
    char key[32];
    std::snprintf(key, sizeof key, "recent_%d", i);
    char *s = nullptr;
    if (prefs_.get(key, s, "") != 0 && s && *s) recent_.push_back(s);
    if (s) std::free(s);
  }
  // 已经删掉的文件不再占着菜单
  recent_.erase(std::remove_if(recent_.begin(), recent_.end(),
                               [](const std::string &p) {
                                 FILE *f = fl_fopen(p.c_str(), "rb");
                                 if (!f) return true;
                                 std::fclose(f);
                                 return false;
                               }),
                recent_.end());

  int v = 0;
  prefs_.get("dark", v, 0);
  dark_ = v != 0;
  prefs_.get("sidebar", v, 1);
  sidebar_visible_ = v != 0;
  prefs_.get("side_w", v, kSideDefaultW);
  set_sidebar_width(v);  // 内部钳制 + layout_children(此刻控件还没建,layout 早退)
  if (std::getenv("PMD_IME_LOG"))
    std::fprintf(stderr, "[side] loaded visible=%d w=%d\n",
                 sidebar_visible_ ? 1 : 0, side_w_);
  // autosavev2：换 key 等于全员重置一次（旧版存过的 autosave:1 不再生效）
  prefs_.get("autosavev2", v, 0);
  autosave_ = v != 0;
  prefs_.get("reveal", v, 1);
  reveal_ = v != 0;
  // source_mode 故意不恢复：软件每次打开都显示渲染好的视图（用户要求），
  // 想看源码用 Ctrl+/ 或左下角 </> 按钮切过去。
  prefs_.get("typewriter", v, 0);
  typewriter_ = v != 0;
  prefs_.get("zoom", zoom_, 0);
  prefs_.get("print_zoom", print_zoom_, 0);
  // 写作宽度档位（em）：0 = 铺满，默认 46em 居中（Typora 式）
  prefs_.get("write_em_x100", v, 4600);
  write_em_ = std::max(0, std::min(20000, v)) / 100.0f;
  prefs_.get("print_mm_l", print_mm_[0], 20);
  prefs_.get("print_mm_r", print_mm_[1], 20);
  prefs_.get("print_mm_t", print_mm_[2], 20);
  prefs_.get("print_mm_b", print_mm_[3], 20);
  for (int i = 0; i < 4; ++i) print_mm_[i] = std::max(0, std::min(60, print_mm_[i]));

  int x = 0, y = 0, w = 0, h = 0;
  prefs_.get("win_x", x, 0);
  prefs_.get("win_y", y, 0);
  prefs_.get("win_w", w, 0);
  prefs_.get("win_h", h, 0);
  if (w >= 640 && h >= 420) {
    // 非最大化时长宽不超过当前屏幕工作区的 70%：换显示器、或上次开得
    // 过大时，把窗口压回来。位置不动，仅钳尺寸。
    int ax = 0, ay = 0, aw = 0, ah = 0;
    const int scr = Fl::screen_num(x, y);
    Fl::screen_work_area(ax, ay, aw, ah, scr < 0 ? 0 : scr);
    if (w > aw * 7 / 10) w = aw * 7 / 10;
    if (h > ah * 7 / 10) h = ah * 7 / 10;
    resize(x, y, w, h);
  }
  // 上次退出时是最大化：先按还原尺寸落位，起来之后再 maximize()
  int mx = 0;
  prefs_.get("win_max", mx, 0);
  start_max_ = (mx != 0);
}

void AppWindow::startup_maximize() {
  if (start_max_) maximize();
}

bool AppWindow::run_geom_selftest(int phase) {
  if (phase == 1) {
    // 普通尺寸 → 最大化 → 退出存盘：偏好里应存还原几何 + win_max:1
    resize(120, 100, 900, 600);
    Fl::wait(0.3);
    maximize();
    Fl::wait(0.3);
    std::fprintf(stderr, "[geom1] after maximize: w=%d h=%d maxed=%d\n", w(), h(),
                 maximize_active() ? 1 : 0);
    quit();
    return maximize_active();
  }
  if (phase == 2) {
    // 上次退出时是最大化：这次启动 boot_cb 已调过 startup_maximize()
    std::fprintf(stderr, "[geom2] startup: w=%d h=%d maxed=%d start_max=%d\n", w(), h(),
                 maximize_active() ? 1 : 0, start_max_ ? 1 : 0);
    quit();
    return maximize_active();
  }
  if (phase == 3) {
    // 取消最大化再退出：偏好里应回到 win_max:0 且几何是还原后的
    un_maximize();
    Fl::wait(0.3);
    std::fprintf(stderr, "[geom3] after restore: x=%d y=%d w=%d h=%d maxed=%d\n", x(), y(),
                 w(), h(), maximize_active() ? 1 : 0);
    quit();
    return !maximize_active();
  }
  std::fprintf(stderr, "[geom] unknown phase %d\n", phase);
  return false;
}

void AppWindow::save_prefs() {
  prefs_.set("last_dir", last_dir_.c_str());
  prefs_.set("dark", dark_ ? 1 : 0);
  prefs_.set("sidebar", sidebar_visible_ ? 1 : 0);
  prefs_.set("side_w", side_w_);
  prefs_.set("autosavev2", autosave_ ? 1 : 0);
  prefs_.set("reveal", reveal_ ? 1 : 0);
  // source_mode 不持久化：启动永远是渲染模式
  prefs_.set("typewriter", typewriter_ ? 1 : 0);
  prefs_.set("zoom", zoom_);
  // 写作宽度（em × 100）：预览/导出 PDF 的内容宽也用它
  prefs_.set("write_em_x100", int(write_em_ * 100 + 0.5f));
  // 打印设置：字号档位 + 页边距（预览「页面设置」与导出共用）
  prefs_.set("print_zoom", print_zoom_);
  prefs_.set("print_mm_l", print_mm_[0]);
  prefs_.set("print_mm_r", print_mm_[1]);
  prefs_.set("print_mm_t", print_mm_[2]);
  prefs_.set("print_mm_b", print_mm_[3]);
  // 最大化状态下 w()/h() 是整个屏幕，直接存它下次启动就会开成「假最大化」；
  // 存的是 resize() 里持续记录的还原几何 + 单独的最大化标志。
  const bool maxed = shown() && maximize_active();
  prefs_.set("win_max", maxed ? 1 : 0);
  if (maxed && rest_w_ > 0) {
    prefs_.set("win_x", rest_x_);
    prefs_.set("win_y", rest_y_);
    prefs_.set("win_w", rest_w_);
    prefs_.set("win_h", rest_h_);
  } else {
    prefs_.set("win_x", x());
    prefs_.set("win_y", y());
    prefs_.set("win_w", w());
    prefs_.set("win_h", h());
  }
  // 最近文件：固定 8 槽全量写。旧版用 recent_count + 循环，某次「没打开文件
  // 就退出」的会话会把 count 覆盖成 0，恢复循环按 count 走，整个列表就丢了
  // （recent_N 键还残留成死数据）——用户遇到的「最近文件关了就没了」就是它。
  // 列表为空时干脆不写 recent 键：没有清空最近列表的 UI，空会话别清历史。
  if (!recent_.empty()) {
    for (int i = 0; i < 8; ++i) {
      char key[32];
      std::snprintf(key, sizeof key, "recent_%d", i);
      prefs_.set(key, i < int(recent_.size()) ? recent_[size_t(i)].c_str() : "");
    }
  }
  prefs_.flush();
}

// ------------------------------------------------------------------ 导航

void AppWindow::goto_block(int block) {
  pmd::MdView *v = editor_->view();
  // 先落光标，再按最终布局滚动。反过来（先滚后落）会踩布局漂移：
  // set_caret 里的 sync_reveal 把源码标记从旧块搬到新块并触发重排，
  // 标记收起/展开会让目标块的 y 平移——旧布局的 y 滚过去之后，
  // scroll_to_caret 又按新布局往回修，就会看到「跳过去又弹回来」。
  v->set_caret(pmd::MdPos(block, 0));
  int x = 0, y = 0;
  if (!v->pos_to_xy(pmd::MdPos(block, 0), &x, &y)) {
    std::fprintf(stderr, "[goto] blk%d pos_to_xy FAILED\n", block);
    return;
  }
  if (std::getenv("PMD_IME_LOG"))
    std::fprintf(stderr, "[goto] blk%d y=%d scroll_before=%d\n", block, y,
                 v->scroll_position());
  v->scroll_to(y > 24 ? y - 24 : 0);
  v->take_focus();
  // scroll_to 触发的那次跟随用的是旧光标；光标已落位，这里对齐一次高亮，
  // 否则点完大纲要等下一次 tick 高亮才动。
  sync_outline_follow();
}

// ------------------------------------------------------------------ 自检

namespace {
bool expect(const char *what, const std::string &got, const std::string &want) {
  if (got == want) {
    std::fprintf(stderr, "[ok]   %s\n", what);
    return true;
  }
  std::fprintf(stderr, "[FAIL] %s\n  got : %s\n  want: %s\n", what, got.c_str(), want.c_str());
  return false;
}

/// 写作宽度档位对应的 em 值（与 build_menu 里的 4 个标签一一对应）
float write_em_for_preset(int i) {
  static const float kEm[4] = {38.0f, 46.0f, 58.0f, 0.0f};  // 0 = 铺满
  return kEm[i];
}
}  // namespace

/// 把条目序列序列化成「label+/-|,」串，断言用。
/// + = 可用，- = 灰，| = 条目后画分隔线。
static std::string dump_ctx(const std::vector<AppWindow::CtxEntry> &e) {
  std::string s;
  for (const AppWindow::CtxEntry &x : e) {
    s += x.label;
    s += x.enabled ? '+' : '-';
    if (x.divider_after) s += '|';
    s += ',';
  }
  return s;
}

bool AppWindow::run_ctx_selftest() {
  bool ok = true;
  ok &= expect("右键菜单：干净状态",
               dump_ctx(build_context_entries(false, false)),
               "剪切-,复制-,粘贴+,全选+|,复制为 HTML-,查找…+,");
  ok &= expect("右键菜单：有选区",
               dump_ctx(build_context_entries(true, false)),
               "剪切+,复制+,粘贴+,全选+|,复制为 HTML+,查找…+,");
  ok &= expect("右键菜单：命中链接置顶",
               dump_ctx(build_context_entries(true, true)),
               "打开链接+,复制链接地址+,剪切+,复制+,粘贴+,全选+|,复制为 HTML+,查找…+,");
  ok &= expect("右键菜单：表格内",
               dump_ctx(build_context_entries(false, false, true)),
               "剪切-,复制-,粘贴+,全选+|,复制为 HTML-,查找…+|,上方插入行+,"
               "下方插入行+,删除行+,左侧插入列+,右侧插入列+,删除列+,");
  if (ok) std::fprintf(stderr, "[ok]   右键菜单条目构造（3 组状态）\n");
  return ok;
}

bool AppWindow::run_format_selftest() {
  bool ok = true;
  pmd::MdView *v = editor_->view();

  editor_->new_document("hello world");
  v->select_all();
  editor_->apply_format(Fmt::Bold);
  ok &= expect("粗体加标记", v->source(), "**hello world**");
  v->select_all();
  editor_->apply_format(Fmt::Bold);
  ok &= expect("粗体再按一次脱掉", v->source(), "hello world");

  v->set_caret_offset(0);
  editor_->apply_format(Fmt::H2);
  ok &= expect("二级标题", v->source(), "## hello world");
  editor_->apply_format(Fmt::H3);
  ok &= expect("换成三级（不叠加 #）", v->source(), "### hello world");
  editor_->apply_format(Fmt::Plain);
  ok &= expect("清除标题", v->source(), "hello world");

  v->select_all();
  editor_->apply_format(Fmt::BulletList);
  ok &= expect("无序列表", v->source(), "- hello world");
  editor_->apply_format(Fmt::Quote);
  ok &= expect("换成引用", v->source(), "> hello world");

  editor_->new_document("abc");
  v->select_all();
  editor_->apply_format(Fmt::InlineCode);
  ok &= expect("行内代码", v->source(), "`abc`");

  editor_->new_document("abc");
  v->select_all();
  editor_->apply_format(Fmt::Link);
  ok &= expect("链接", v->source(), "[abc](url)");

  editor_->new_document("");
  v->set_caret_offset(0);
  editor_->apply_format(Fmt::Table);
  ok &= expect("插入表格", v->source(), "\n| 列 1 | 列 2 |\n| --- | --- |\n|  |  |\n");

  // ---- 空文档光标：文档被删空后必须还能落光标、打字 ----
  // 曾踩的坑：增量重解析把源码删空后产出 0 块（空文档 placeholder 只在
  // 全量 reparse 那条路补），光标永远 invalid——画不出、点不出、打不进。
  {
    editor_->new_document("");
    v->insert_at_caret("A", 1);
    ok &= expect("空文档打字", v->source(), "A");

    editor_->new_document("hello world");
    v->select_all();
    v->replace_range(0, 11, "", 0);
    v->insert_at_caret("B", 1);
    ok &= expect("全选删空后打字", v->source(), "B");

    editor_->new_document("\n");
    v->insert_at_caret("C", 1);
    ok &= expect("首行空行打字不补前导换行", v->source(), "C\n");

    editor_->new_document("a\n\nb\n");
    v->set_caret_offset(2);  // 落在两段之间的空行
    v->insert_at_caret("C", 1);
    // 前补 \n 分隔上一段、后补 \n 分隔下一段，C 才是真正独立的段落
    ok &= expect("两段间空行打字 = 新建段落", v->source(), "a\n\nC\n\nb\n");
  }

  {
    int n = 0;
    ok &= expect("替换全部", mdpad_replace_all("aa bb aa", "aa", "X", true, &n), "X bb X");
    if (n != 2) {
      std::fprintf(stderr, "[FAIL] 替换计数应为 2，实际 %d\n", n);
      ok = false;
    }
    ok &= expect("替换全部（不区分大小写）", mdpad_replace_all("Aa aa", "aa", "X", true, &n), "X X");
    ok &= expect("替换全部（区分大小写）", mdpad_replace_all("Aa aa", "aa", "X", false, &n), "Aa X");
  }

  // 替换走真实控件路径：FindBar 的替换当前/全部替换由自检直调（按键模拟不了），
  // 覆盖纯函数测不到的部分——命中定位、替换后的重新查找、撤销还原。
  {
    // 替换当前：命中处被替换，计数递减，查找自动落到下一个命中
    editor_->new_document("aa bb aa aa\n");
    find_->set_query("aa", "X");
    find_->do_replace_one();
    ok &= expect("替换当前", v->source(), "X bb aa aa\n");
    if (v->find_count() != 2) {
      std::fprintf(stderr, "[FAIL] 替换当前后计数应为 2，实际 %d\n", v->find_count());
      ok = false;
    }

    // 大小写开关默认关：命中 Alpha 也能被 "alpha" 替换
    editor_->new_document("Alpha aa\n");
    find_->set_query("alpha", "Y");
    find_->do_replace_one();
    ok &= expect("替换当前（不区分大小写）", v->source(), "Y aa\n");

    // 全部替换 + 撤销：一次 replace_range 一条撤销记录，Ctrl+Z 一步还原原文
    editor_->new_document("aa bb aa\n");
    find_->set_query("aa", "X");
    find_->do_replace_all();
    ok &= expect("全部替换（控件路径）", v->source(), "X bb X\n");
    if (!v->can_undo()) {
      std::fprintf(stderr, "[FAIL] 全部替换后应可撤销\n");
      ok = false;
    }
    v->undo();
    ok &= expect("全部替换撤销还原", v->source(), "aa bb aa\n");

    // 替换串包含查询串（a→aa）：整篇只扫一遍，不重扫不翻倍
    editor_->new_document("a b\n");
    find_->set_query("a", "aa");
    find_->do_replace_all();
    ok &= expect("替换串包含查询串", v->source(), "aa b\n");
  }

  // 源码标记不许动坐标：光标画在哪，点回去还得是同一个字符，源码一个字节都不能变。
  // 这是 P3 最要紧的一条——标记一插进去，行的宽度、折行位置都变了，
  // 一旦它顺带改了字符偏移，光标就会跳、选区就会串。
  {
    editor_->new_document("# 标题\n\n前 **粗体** 与 `码` 和 [链](u) 后\n");
    v->set_caret(pmd::MdPos(2, 0));  // 落在带标记的那一段，标记这才现身
    const std::string before = v->source();
    const int nch = v->document().block_char_count(2);
    int bad = 0, tested = 0;
    for (int ch = 0; ch <= nch; ++ch) {
      int x = 0, y = 0, h = 0;
      if (!v->pos_to_xy(pmd::MdPos(2, ch), &x, &y, &h)) continue;
      pmd::MdPos back;
      if (!v->pos_at(v->x() + x + 1, v->y() + y + h / 2, &back)) continue;
      ++tested;
      if (back.block != 2 || back.ch != ch) ++bad;
    }
    if (bad != 0 || tested < nch) {
      std::fprintf(stderr, "[FAIL] 标记与光标往返：%d 处对不上（测了 %d / %d 个字符）\n", bad, tested,
                   nch);
      ok = false;
    } else {
      std::fprintf(stderr, "[ok]   标记与光标往返（%d 个字符）\n", tested);
    }
    if (v->source() != before) {
      std::fprintf(stderr, "[FAIL] 显示源码标记改动了正文\n");
      ok = false;
    }
  }

  // 空 alt 的图片不能丢：`![](a.png)` 的 alt 是空的，md4c 一个 text 回调都不给，
  // 解析器要是只靠 text 建 span，图片就整个消失（粘贴图片走的正是这种写法）。
  {
    const std::string h = pmd::markdown_to_html("![](a.png)后面有字\n");
    if (h.find("<img src=\"a.png\"") == std::string::npos) {
      std::fprintf(stderr, "[FAIL] 空 alt 的图片被丢掉了\n");
      ok = false;
    } else {
      std::fprintf(stderr, "[ok]   空 alt 图片\n");
    }
  }

  // 源码模式：整篇按行切成块，但编辑能力一点不能丢。
  // 这一组断言守的是「切过去→改→切回来」这条完整回路。
  {
    const std::string text = "# 标题\n\n正文 **粗** 和 `码`\n";
    editor_->new_document(text.c_str());
    set_source_mode(true);

    // 行数 = 换行符数 + 1（末尾那个空行同样是一行一块）
    const int want_blocks = 4;
    const int got_blocks = int(v->document().blocks.size());
    if (got_blocks != want_blocks) {
      std::fprintf(stderr, "[FAIL] 源码模式块数应为 %d，实际 %d\n", want_blocks, got_blocks);
      ok = false;
    } else {
      std::fprintf(stderr, "[ok]   源码模式按行切块（%d 行）\n", got_blocks);
    }

    // 标记必须原样留在文本里——这正是源码模式存在的意义
    std::string first;
    for (const pmd::Span &sp : v->document().blocks[0].spans) first += sp.text;
    ok &= expect("源码模式保留标记", first, "# 标题");

    // 源码模式下行宽变了，字符坐标不能跟着变
    const int nch = v->document().block_char_count(2);
    int bad = 0, tested = 0;
    for (int ch = 0; ch <= nch; ++ch) {
      int x = 0, y = 0, h = 0;
      if (!v->pos_to_xy(pmd::MdPos(2, ch), &x, &y, &h)) continue;
      pmd::MdPos back;
      if (!v->pos_at(v->x() + x + 1, v->y() + y + h / 2, &back)) continue;
      ++tested;
      if (back.block != 2 || back.ch != ch) ++bad;
    }
    if (bad != 0 || tested < nch) {
      std::fprintf(stderr, "[FAIL] 源码模式光标往返：%d 处对不上（测了 %d / %d）\n", bad, tested, nch);
      ok = false;
    } else {
      std::fprintf(stderr, "[ok]   源码模式光标往返（%d 个字符）\n", tested);
    }

    // 在源码里改一行，字节要精确写回
    v->set_caret(pmd::MdPos(2, 0));
    v->insert_at_caret("> ");
    ok &= expect("源码模式可编辑", v->source(), "# 标题\n\n> 正文 **粗** 和 `码`\n");

    // 切回去：内容一字不差，而且重新按 Markdown 解析出标题块
    set_source_mode(false);
    ok &= expect("切回渲染模式内容不变", v->source(), "# 标题\n\n> 正文 **粗** 和 `码`\n");
    bool has_heading = false;
    for (const pmd::Block &b : v->document().blocks)
      if (b.kind == pmd::BlockKind::Heading) has_heading = true;
    if (!has_heading) {
      std::fprintf(stderr, "[FAIL] 切回后没有解析出标题块\n");
      ok = false;
    } else {
      std::fprintf(stderr, "[ok]   切回后重新按 Markdown 解析\n");
    }
  }

  // 大文件下的源码模式开销：切过去一次、改一个字一次，各多久。
  // 只在 PMD_IME_LOG 打开时打印——这个数字决定要不要给源码模式做行级增量。
  if (std::getenv("PMD_IME_LOG")) {
    std::string big;
    for (int i = 0; i < 40; ++i) {
      big += "# 第 " + std::to_string(i) + " 节\n\n";
      for (int k = 0; k < 400; ++k)
        big += "- 这是第 " + std::to_string(k) + " 行 **粗体** 和 `代码`，凑长度用。\n";
    }
    editor_->new_document(big.c_str());
    const double t0 = now_sec();
    set_source_mode(true);
    const double t1 = now_sec();
    v->insert_at_caret("x");
    const double t2 = now_sec();
    std::fprintf(stderr, "[perf] 源码模式 %d 行 / %d KB：切入 %.0f ms，敲一个字 %.0f ms\n",
                 int(v->document().blocks.size()), int(big.size() / 1024), (t1 - t0) * 1000,
                 (t2 - t1) * 1000);
    set_source_mode(false);
  }

  // 点大纲跳到某一节，高亮必须停在那一节。
  //
  // 这里守的是一个很容易复发的错觉：跳转时标题上方会留 24px 呼吸空间，
  // 严格按「视野顶部」判定的话，顶部那几像素还属于上一节——点了 3.4，
  // 正文到了 3.4，高亮却显示 3.3。
  {
    // 侧栏可见性来自用户 prefs——真实环境可能把侧栏关着,而
    // sync_outline_follow 第一行就是「侧栏不可见直接 return」,
    // 这条交互测试会被用户配置污染。测试期间强制可见,测完恢复。
    const bool saved_sidebar = sidebar_visible_;
    sidebar_visible_ = true;
    const std::string sect =
        "# 3.3 状态码约定\n\n" + std::string(4200, 'a') + "\n\n"
        "### 3.4 参数规则\n\n正文。\n\n"
        "### 3.5 分页\n\n分页说明。\n";
    editor_->new_document(sect.c_str());
    outline_dirty_ = true;
    update_status();

    goto_block(4);  // 0=#3.3 1=空 2=长段落 3=空 4=###3.4
    const int act = side_->active_block();
    if (act != 4) {
      std::fprintf(stderr, "[FAIL] 跳到大纲第 3.4 节，高亮却停在块 %d（应为 4）\n", act);
      ok = false;
    } else {
      std::fprintf(stderr, "[ok]   大纲跳转后高亮跟到该节\n");
    }
    sidebar_visible_ = saved_sidebar;
  }

  // 大纲栏宽度可调:钳制、编辑区跟随、手柄命中判定
  // (初始值来自用户 prefs,不硬编码;只验证钳制与跟随)
  {
    const int saved_w = side_w_;
    const bool saved_vis = sidebar_visible_;
    sidebar_visible_ = true;

    set_sidebar_width(100);
    ok &= expect("侧栏:下限钳到 160", std::to_string(side_w_), "160");
    ok &= expect("侧栏:编辑区左缘跟随 160", std::to_string(tabs_[size_t(cur_)]->x()),
                 "160");
    set_sidebar_width(9999);
    const int hi = std::max(200, std::min(480, w() - 320));
    ok &= expect("侧栏:上限钳制", std::to_string(side_w_), std::to_string(hi));
    ok &= expect("侧栏:编辑区左缘跟随上限", std::to_string(tabs_[size_t(cur_)]->x()),
                 std::to_string(hi));

    // 手柄命中:右缘 ±3px、纵向在栏内才算;栏外和编辑区深处不算
    const int top = kMenuH + kToolH + kTabH;
    ok &= expect("侧栏:手柄命中右缘", over_sidebar_edge(side_w_, top + 40) ? "1" : "0", "1");
    ok &= expect("侧栏:手柄不误伤编辑区", over_sidebar_edge(side_w_ + 60, top + 40) ? "1" : "0", "0");

    set_sidebar_width(saved_w);
    ok &= expect("侧栏:恢复原宽", std::to_string(side_w_), std::to_string(saved_w));
    sidebar_visible_ = saved_vis;
    layout_children();
  }

  // 文件重新加载：内存里的未保存改动被磁盘版本替换。
  // quiet 会话里 reload_file 视为已确认，正好走完整路径。
  {
    const std::string rp = "reload_selftest_tmp.md";
    FILE *f = fl_fopen(rp.c_str(), "wb");
    std::fputs("磁盘版本", f);
    std::fclose(f);
    std::string err;
    ok &= expect("reload: 打开测试文件", editor_->load(rp, &err) ? "ok" : "fail", "ok");
    v->select_all();
    editor_->apply_format(Fmt::Bold);
    ok &= expect("reload: 改动已置脏", editor_->dirty() ? "ok" : "fail", "ok");
    reload_file();
    ok &= expect("reload: 内容回到磁盘版本", v->source(), "磁盘版本");
    ok &= expect("reload: 重载后不再脏", editor_->dirty() ? "1" : "0", "0");

    // 撤销回原文（磁盘版本）时脏标记要自动消失——关闭才不会多问一次保存
    editor_->new_document();  // 先甩掉上一段的撤销历史
    ok &= expect("undo-clean: 打开测试文件", editor_->load(rp, &err) ? "ok" : "fail", "ok");
    v->select_all();
    editor_->apply_format(Fmt::Bold);
    ok &= expect("undo-clean: 改动已置脏", editor_->dirty() ? "1" : "0", "1");
    v->undo();
    ok &= expect("undo-clean: 撤销回磁盘版本", v->source(), "磁盘版本");
    ok &= expect("undo-clean: 撤销后不再脏", editor_->dirty() ? "1" : "0", "0");
    std::remove(rp.c_str());
  }

  // 刷新保位：内容没变时滚动像素和光标偏移都要原样保留
  {
    const std::string rp2 = "reload_pos_tmp.md";
    FILE *f = fl_fopen(rp2.c_str(), "wb");
    for (int i = 0; i < 80; ++i)
      std::fprintf(f, "第 %d 段正文内容，用来撑出足够的滚动高度。\n\n", i);
    std::fclose(f);
    std::string err2;
    ok &= expect("reload-pos: 打开长文档", editor_->load(rp2, &err2) ? "ok" : "fail", "ok");
    v->set_caret_offset(2000);
    const int want_caret = v->caret_offset();
    v->scroll_to(600);
    const int want_scroll = v->scroll_position();
    ok &= expect("reload-pos: 前置滚动已生效", std::to_string(want_scroll), "600");
    reload_file();  // quiet 会话视为已确认
    ok &= expect("reload-pos: 滚动位置保持",
                 std::to_string(v->scroll_position()), std::to_string(want_scroll));
    ok &= expect("reload-pos: 光标偏移保持",
                 std::to_string(v->caret_offset()), std::to_string(want_caret));
    Fl::wait();
    Fl::wait();  // 数帧后复查，防止后续跟随逻辑把位置拉走
    ok &= expect("reload-pos: 数帧后滚动仍保持",
                 std::to_string(v->scroll_position()), std::to_string(want_scroll));
    ok &= expect("reload-pos: 数帧后光标仍保持",
                 std::to_string(v->caret_offset()), std::to_string(want_caret));
    std::remove(rp2.c_str());
  }

  // ---- 回车行为（对齐 Typora）----
  {
    // 代码块：单个换行，绝不插空行
    editor_->new_document("```bash\nline1\nline2\n```\n");
    v->set_caret_offset(int(std::strlen("```bash\nline1")));  // line1 行尾
    v->handle_edit_key(FL_Enter);
    ok &= expect("代码块行尾回车 = 单换行", v->source(),
                 "```bash\nline1\n\nline2\n```\n");
    ok &= expect("代码块回车后光标到下一行行首", std::to_string(v->caret_offset()), "15");

    // 源码模式：回车就是裸换行，不翻倍
    editor_->new_document("aaa\nbbb\n");
    v->source_mode(true);
    v->set_caret_offset(3);
    v->handle_edit_key(FL_Enter);
    ok &= expect("源码模式回车 = 单换行", v->source(), "aaa\n\nbbb\n");
    v->source_mode(false);

    // 列表：行尾续空项
    editor_->new_document("- one\n- two\n");
    v->set_caret_offset(5);  // one 行尾
    v->handle_edit_key(FL_Enter);
    ok &= expect("列表行尾回车续空项", v->source(), "- one\n- \n- two\n");
    // 空项上再回车 = 跳出列表（空项被删掉）
    v->handle_edit_key(FL_Enter);
    ok &= expect("空列表项回车跳出列表", v->source(), "- one\n\n- two\n");

    // 列表：行中回车把一项切成两项（标记延续）
    editor_->new_document("- abcdef\n");
    v->set_caret_offset(int(std::strlen("- abc")));
    v->handle_edit_key(FL_Enter);
    ok &= expect("列表行中回车切两项", v->source(), "- abc\n- def\n");

    // 有序列表：序号自增
    editor_->new_document("1. aaa\n2. bbb\n");
    v->set_caret_offset(int(std::strlen("1. aaa")));
    v->handle_edit_key(FL_Enter);
    ok &= expect("有序列表回车序号自增", v->source(), "1. aaa\n2. \n2. bbb\n");

    // 引用：行尾延续 "> "；空引用行回车跳出
    editor_->new_document("> 引用一\n> 引用二\n");
    v->set_caret_offset(int(std::strlen("> 引用一")));
    v->handle_edit_key(FL_Enter);
    ok &= expect("引用行尾回车延续 > ", v->source(), "> 引用一\n> \n> 引用二\n");
    v->handle_edit_key(FL_Enter);
    ok &= expect("空引用行回车跳出引用", v->source(), "> 引用一\n\n> 引用二\n");

    // 引用：行中回车切成两行引用
    editor_->new_document("> 引用内容\n");
    v->set_caret_offset(int(std::strlen("> 引用")));
    v->handle_edit_key(FL_Enter);
    ok &= expect("引用行中回车切两行", v->source(), "> 引用\n> 内容\n");

    // 普通段落：行中回车 = 软换行断块（单换行，Typora 同款紧挨两行）
    editor_->new_document("第一段第二段\n");
    v->set_caret_offset(int(std::strlen("第一段")));
    v->handle_edit_key(FL_Enter);
    ok &= expect("段落行中回车软换行断开", v->source(), "第一段\n第二段\n");
    ok &= expect("段落行中回车光标到第二行行首", std::to_string(v->caret_offset()),
                 std::to_string(int(std::strlen("第一段")) + 1));

    // 行尾回车（块内还有软换行行）：出新行，源码多一个换行（Typora 同款）
    editor_->new_document("甲乙\n丙丁\n");
    v->set_caret_offset(int(std::strlen("甲乙")));  // 第一行行尾（软换行前）
    v->handle_edit_key(FL_Enter);
    ok &= expect("软换行行尾回车出新行", v->source(), "甲乙\n\n丙丁\n");
    ok &= expect("软换行行尾回车光标在新行上", std::to_string(v->caret_offset()),
                 std::to_string(int(std::strlen("甲乙")) + 1));

    // 行尾回车（块的收尾换行）：新开一行（ghost），接着打字两行紧挨
    editor_->new_document("prev\n\n## Title\n");
    v->set_caret_offset(4);  // prev 行尾
    v->handle_edit_key(FL_Enter);
    ok &= expect("上行行尾回车标题前加空行", v->source(), "prev\n\n\n## Title\n");
    ok &= expect("上行行尾回车光标在新空行上", std::to_string(v->caret_offset()), "5");

    // 块首回车（标题）：空行开在 "## " 之前，标题不能散架
    editor_->new_document("prev\n\n## Title\n");
    v->set_caret_offset(int(std::strlen("prev\n\n## ")));  // 内容开头（ch=0）
    v->handle_edit_key(FL_Enter);
    ok &= expect("块首回车标题不散架", v->source(), "prev\n\n\n## Title\n");
    // 光标留在标题内容开头（拆块语义：空段落归上方，光标在拆分点之后），
    // 不要送上新空行——Typora 在标题行首回车后接着打字是往标题里打的
    ok &= expect("块首回车光标留在标题里", std::to_string(v->caret_offset()), "10");

    // ---------------- 表格增删行列 ----------------
    const std::string tbl =
        "prev\n\n| a | b | c |\n| --- | --- | --- |\n| 1 | 2 | 3 |\n| 4 | 5 | 6 |\n";
    const size_t at_2 = tbl.find("| 2 |");
    editor_->new_document(tbl.c_str());
    v->set_caret_offset(int(at_2) + 2);  // body 行「2」格（rows[1].col[1]）

    ok &= expect("表格下方插行", v->table_insert_row(true) ? "1" : "0", "1");
    ok &= expect("下方插行源码", v->source(),
                 "prev\n\n| a | b | c |\n| --- | --- | --- |\n| 1 | 2 | 3 |\n"
                 "|   |   |   |\n| 4 | 5 | 6 |\n");
    // 新行插在源码行 3（| 4 | 5 | 6 |）之前（行首 = 54）；光标 = 54 + 1 + 4*1
    // 落在新行格 1 的占位空白上（空 cell 已补 span，摊平模型可映射）
    ok &= expect("下方插行光标在新行同列格", std::to_string(v->caret_offset()), "59");

    editor_->new_document(tbl.c_str());
    v->set_caret_offset(int(at_2) + 2);
    ok &= expect("表格上方插行", v->table_insert_row(false) ? "1" : "0", "1");
    ok &= expect("上方插行源码", v->source(),
                 "prev\n\n| a | b | c |\n| --- | --- | --- |\n"
                 "|   |   |   |\n| 1 | 2 | 3 |\n| 4 | 5 | 6 |\n");

    editor_->new_document(tbl.c_str());
    v->set_caret_offset(int(at_2) + 2);
    ok &= expect("表格删行", v->table_remove_row() ? "1" : "0", "1");
    ok &= expect("删行源码", v->source(),
                 "prev\n\n| a | b | c |\n| --- | --- | --- |\n| 4 | 5 | 6 |\n");

    editor_->new_document(tbl.c_str());
    v->set_caret_offset(int(at_2) + 2);
    ok &= expect("右侧插列", v->table_insert_col(true) ? "1" : "0", "1");
    ok &= expect("右侧插列源码", v->source(),
                 "prev\n\n| a | b |  | c |\n| --- | --- | --- | --- |\n"
                 "| 1 | 2 |  | 3 |\n| 4 | 5 |  | 6 |\n");

    editor_->new_document(tbl.c_str());
    v->set_caret_offset(int(at_2) + 2);
    ok &= expect("左侧插列", v->table_insert_col(false) ? "1" : "0", "1");
    ok &= expect("左侧插列源码", v->source(),
                 "prev\n\n| a |  | b | c |\n| --- | --- | --- | --- |\n"
                 "| 1 |  | 2 | 3 |\n| 4 |  | 5 | 6 |\n");

    editor_->new_document(tbl.c_str());
    v->set_caret_offset(int(at_2) + 2);
    ok &= expect("表格删列", v->table_remove_col() ? "1" : "0", "1");
    ok &= expect("删列源码", v->source(),
                 "prev\n\n| a | c |\n| --- | --- |\n| 1 | 3 |\n| 4 | 6 |\n");

    // 表头上删行 = 删整表（含行尾换行）
    editor_->new_document(tbl.c_str());
    v->set_caret_offset(int(tbl.find("| a |")) + 2);
    ok &= expect("表头上删行=删整表", v->table_remove_row() ? "1" : "0", "1");
    ok &= expect("删整表源码", v->source(), "prev\n\n");

    // 只剩一列时删列 = 删整表
    editor_->new_document("prev\n\n| a |\n| --- |\n| 1 |\n");
    v->set_caret_offset(int(std::strlen("prev\n\n| a |")) - 2);
    ok &= expect("一列表删列=删整表", v->table_remove_col() ? "1" : "0", "1");
    ok &= expect("一列删列源码", v->source(), "prev\n\n");

    // 最后一行下方插行（悬浮按钮/右键菜单的「追加行」路径）：插入点在最后
    // 一行的 \n 之后，新行不能粘进最后一行
    editor_->new_document(tbl.c_str());
    v->set_caret_offset(int(tbl.find("| 4 |")) + 2);  // 最后一行（rows[2]）
    ok &= expect("最后一行下方插行", v->table_insert_row(true) ? "1" : "0", "1");
    ok &= expect("最后一行下方插行源码", v->source(),
                 "prev\n\n| a | b | c |\n| --- | --- | --- |\n| 1 | 2 | 3 |\n"
                 "| 4 | 5 | 6 |\n|   |   |   |\n");

    // \| 转义：竖线在格内容里不拆列，插列后原样保留
    editor_->new_document("prev\n\n| a\\|b | c |\n| --- | --- |\n| 1 | 2 |\n");
    v->set_caret_offset(int(std::strlen("prev\n\n| a\\|b |")) - 2);  // 格 0
    ok &= expect("转义格插列", v->table_insert_col(true) ? "1" : "0", "1");
    ok &= expect("转义格插列源码", v->source(),
                 "prev\n\n| a\\|b |  | c |\n| --- | --- | --- |\n| 1 |  | 2 |\n");

    // 光标在空 cell（末行整行空白）上删行——悬浮按钮点 − 的路径
    editor_->new_document(
        "prev\n\n| a | b | c |\n| --- | --- | --- |\n| 1 | 2 | 3 |\n|   |   |   |\n");
    v->set_caret_offset(55);  // 空行行首 pipe 之后的空白（cell 0 占位处）
    ok &= expect("空行删行", v->table_remove_row() ? "1" : "0", "1");
    ok &= expect("空行删行源码", v->source(),
                 "prev\n\n| a | b | c |\n| --- | --- | --- |\n| 1 | 2 | 3 |\n");

    // ---------------- 表格悬浮按钮 ----------------
    editor_->new_document(tbl.c_str());
    v->set_caret_offset(int(at_2) + 2);  // 光标进表格，按钮才出现
    const std::vector<pmd::MdView::TableBtn> btns = v->table_buttons();
    int n_col = 0, n_row = 0, n_plus_only = 0;
    for (const auto &b : btns) {
      if (b.is_col) ++n_col;
      else ++n_row;
      if (b.plus_only) ++n_plus_only;
    }
    ok &= expect("悬浮按钮数量", std::to_string(int(btns.size())), "8");
    ok &= expect("悬浮按钮列/行分组", std::to_string(n_col) + "/" + std::to_string(n_row), "4/4");
    ok &= expect("悬浮按钮追加项", std::to_string(n_plus_only), "2");
    // 命中：列按钮上半是 +（左插列），下半是 −（删列）
    int half = -1;
    v->table_button_hit(btns[0].x + 5, btns[0].y + 3, &half);
    ok &= expect("悬浮按钮命中上半", std::to_string(half), "0");
    v->table_button_hit(btns[0].x + 5, btns[0].y + btns[0].h - 3, &half);
    ok &= expect("悬浮按钮命中下半", std::to_string(half), "1");
    ok &= expect("悬浮按钮脱靶", std::to_string(v->table_button_hit(-100, -100, &half)), "-1");
  }

  // ---------------- 打印分页（预览/导出共用 plan_print）----------------
  {
    // 造一篇长文档：40 段，A4 版心下必然多页
    std::string longdoc;
    for (int i = 0; i < 40; ++i)
      longdoc += "## 第 " + std::to_string(i + 1) + " 节\n\n正文段落，字数足够换行排版，"
                 "验证分页断点只落在行边界上。\n\n";
    editor_->new_document(longdoc.c_str());
    mdpad::PrintLayout pl1, pl2;
    ok &= expect("打印分页：有内容",
                 mdpad::plan_print(v, 0, 0, print_mm_, pl1) ? "1" : "0", "1");
    ok &= expect("打印分页：页数 > 1", pl1.pages() > 1 ? "1" : "0", "1");
    ok &= expect("打印分页：首页从 0 开始",
                 std::to_string(pl1.tops.front()), "0");
    ok &= expect("打印边距换算 20mm",
                 std::to_string(mdpad::mm2pt(20)), "57");
    // 边距收窄 → 版心更宽 → 页数不增
    const int narrow[4] = {10, 10, 10, 10};
    mdpad::PrintLayout pln;
    mdpad::plan_print(v, 0, 0, narrow, pln);
    ok &= expect("窄边距页数不增", pln.pages() <= pl1.pages() ? "1" : "0", "1");
    ok &= expect("窄边距版心更宽", pln.avail_w > pl1.avail_w ? "1" : "0", "1");
    // 边距拉满 60mm → 版心钳住最小 200pt，分页不死循环
    const int wide[4] = {60, 60, 60, 60};
    mdpad::PrintLayout plw;
    ok &= expect("超大边距钳住版心",
                 mdpad::plan_print(v, 0, 0, wide, plw) || plw.pages() >= 1 ? "1" : "0",
                 "1");
    bool mono = true;  // 断点严格递增且每页内容都不超过版心高
    for (size_t i = 1; i < pl1.tops.size(); ++i) {
      if (pl1.tops[i] <= pl1.tops[i - 1]) mono = false;
      if (pl1.tops[i] - pl1.tops[i - 1] > pl1.avail_h) mono = false;
    }
    ok &= expect("打印分页：断点递增且不超版心高", mono ? "1" : "0", "1");
    // 内容放大 120% → 页数不减（可能更多）
    mdpad::plan_print(v, 120, 0, print_mm_, pl2);
    ok &= expect("打印分页：内容放大页数不减", pl2.pages() >= pl1.pages() ? "1" : "0", "1");
    // 打印字号映射：80% → 12pt，跟随编辑器 → 编辑器档位
    ok &= expect("打印字号映射 80%",
                 std::to_string(mdpad::content_size_delta(80, 0)), "-3");
    ok &= expect("打印字号跟随编辑器",
                 std::to_string(mdpad::content_size_delta(0, 3)), "3");
  }

  // --- 多 tab ---
  {

    // 两个临时文件
    char pa[MAX_PATH], pb[MAX_PATH];
    std::snprintf(pa, sizeof pa, "%s\\mdpad_tab_a.md", std::getenv("TEMP"));
    std::snprintf(pb, sizeof pb, "%s\\mdpad_tab_b.md", std::getenv("TEMP"));
    const char *ca = "# 文档A\n\n内容甲。\n", *cb2 = "# 文档B\n\n内容乙。\n";
    FILE *f = fl_fopen(pa, "wb");
    std::fwrite(ca, 1, std::strlen(ca), f);
    std::fclose(f);
    f = fl_fopen(pb, "wb");
    std::fwrite(cb2, 1, std::strlen(cb2), f);
    std::fclose(f);

    // 初始是唯一空白 tab：打开文件复用它，不产生第二个 tab
    editor_->new_document("");
    open_path(pa);
    ok &= expect("空白 tab 复用：仍 1 个 tab", std::to_string(tabs_.size()), "1");
    ok &= expect("空白 tab 复用：加载了 A", editor_->path(), pa);

    // 再打开 B：新 tab，cur 落在 B
    open_path(pb);
    ok &= expect("新文件开新 tab", std::to_string(tabs_.size()), "2");
    ok &= expect("当前是 B", editor_->path(), pb);
    ok &= expect("当前 tab 下标", std::to_string(cur_), "1");

    // 重复打开 A：跳回已有 tab，不重复开
    open_path(pa);
    ok &= expect("重复打开跳转不新开", std::to_string(tabs_.size()), "2");
    ok &= expect("跳回 A", std::to_string(cur_), "0");

    // 切换回来：editor_ 跟着走，内容还在
    switch_to(1);
    ok &= expect("切换后当前是 B", editor_->path(), pb);
    ok &= expect("B 内容还在",
                 editor_->view()->source().rfind("# 文档B", 0) == 0 ? "1" : "0", "1");

    // 关闭当前 tab（B）：回到 A
    close_tab(1);
    ok &= expect("关闭 B 后回到 A", editor_->path(), pa);
    ok &= expect("关闭 B 后 1 个 tab", std::to_string(tabs_.size()), "1");

    // 关闭最后一个：复用为空白，窗口不空
    close_tab(0);
    ok &= expect("关闭最后一个后仍 1 个 tab", std::to_string(tabs_.size()), "1");
    ok &= expect("关闭最后一个后是空白", editor_->path().empty() ? "1" : "0", "1");
    ok &= expect("tab 下标归零", std::to_string(cur_), "0");
    std::remove(pa);
    std::remove(pb);
  }

  // --- 拖放路径解析：file:// URI + %20 转义；非 md / 不存在的行返回空 ---
  {
    FILE *fa = fl_fopen("drag_a.md", "wb");
    std::fwrite("# A\n", 1, 4, fa);
    std::fclose(fa);
    FILE *fb = fl_fopen("drag a.md", "wb");
    std::fwrite("# B\n", 1, 4, fb);
    std::fclose(fb);
    ok &= expect("拖放直取路径",
                 mdpad_dropped_path("drag_a.md", int(std::strlen("drag_a.md"))) == "drag_a.md" ? "1" : "0", "1");
    ok &= expect("拖放 URI 解码",
                 mdpad_dropped_path("file:///drag%20a.md", int(std::strlen("file:///drag%20a.md"))) == "drag a.md" ? "1" : "0", "1");
    ok &= expect("拖放多行取首行",
                 mdpad_dropped_path("file:///drag%20a.md\ndrag_a.md",
                                    int(std::strlen("file:///drag%20a.md\ndrag_a.md"))) == "drag a.md" ? "1" : "0", "1");
    ok &= expect("拖放非 md 返回空",
                 mdpad_dropped_path("not_md.pdf", int(std::strlen("not_md.pdf"))).empty() ? "1" : "0", "1");
    ok &= expect("拖放不存在返回空",
                 mdpad_dropped_path("missing_selftest.md", int(std::strlen("missing_selftest.md"))).empty() ? "1" : "0", "1");
    std::remove("drag_a.md");
    std::remove("drag a.md");
  }

  // Typora 版式参数(2026-11 对齐):防止以后误改回旧值。
  // 标题字号比例、行距、表格内边距、块间距;标题横线/TOC 下划线在 draw 层,
  // 走 --snapshot 视觉验证(build/shot_style.bmp)。
  {
    const pmd::Theme t = mdpad::theme_for(false, 0);
    ok &= expect("版式:正文字号 16", std::to_string(t.base_size), "16");
    ok &= expect("版式:行距系数 1.6(行高=字号×1.6,CSS 语义)",
                 std::to_string(int(t.line_leading * 100 + 0.5f)), "160");
    ok &= expect("版式:h1 = 2em", std::to_string(int(t.heading_scale[1] * 100 + 0.5f)), "200");
    ok &= expect("版式:h2 = 1.5em", std::to_string(int(t.heading_scale[2] * 100 + 0.5f)), "150");
    ok &= expect("版式:h3 = 1.25em", std::to_string(int(t.heading_scale[3] * 100 + 0.5f)), "125");
    ok &= expect("版式:表格竖向内边距 8", std::to_string(t.table_pad_v), "8");
    ok &= expect("版式:表格横向内边距 10", std::to_string(t.table_pad_h), "10");
    ok &= expect("版式:块间距 13", std::to_string(t.block_gap), "13");
    // 代码着色配色(亮色 = 从 Typora 截图采样的 CodeMirror 默认主题)
    ok &= expect("版式:代码关键字色 0x770088", std::to_string(t.rgb_code_kw),
                 std::to_string(0x770088));
    ok &= expect("版式:代码注释色 0x008000", std::to_string(t.rgb_code_cmt),
                 std::to_string(0x008000));
    ok &= expect("版式:表格斑马纹色 0xF6F8FA", std::to_string(t.rgb_table_zebra),
                 std::to_string(0xF6F8FA));
    // 标题上方附加 3:排版栈 = 段落外距 13 + 3 = 16 = Typora h1-h6 margin-top 1rem
    ok &= expect("版式:标题上方附加间距 3(合计 16px)", std::to_string(t.heading_gap), "3");

    // 目录块外距(Typora .md-toc margin-top:20px / padding-bottom:20px):
    // 排版层换算 = 上方 段落外距13+6≈20、下方 20+13=33。用行 y 位置实测:
    // parse-only 文档无 ghost 空行,块间距离就是 gap_after(prev)+gap_before(cur)
    {
      pmd::Document d = pmd::parse_markdown(
          "# 甲\n\n[toc]\n\n## 乙\n\n正文。\n");
      pmd::Layout lay;
      lay.build(d, t, 600);
      const std::vector<pmd::Line> &L = lay.lines();
      int y_h1 = -1, y_toc0 = -1, y_h2 = -1;
      for (size_t i = 0; i < L.size(); ++i) {
        const pmd::Block &b = d.blocks[size_t(L[i].block)];
        if (b.kind == pmd::BlockKind::Heading && b.level == 1 && y_h1 < 0)
          y_h1 = L[i].y;
        if (L[i].toc_target >= 0 && y_toc0 < 0) y_toc0 = L[i].y;
        if (b.kind == pmd::BlockKind::Heading && b.level == 2 && y_h2 < 0)
          y_h2 = L[i].y;
      }
      // h1 行高 = 32×1.6 = 51;h1 行底 → 目录首行 = gap_after(h1) 12 + toc 上距 6
      const int lh = int(16 * t.line_leading + 0.5f);
      const int h1h = int(32 * t.line_leading);
      ok &= expect("目录:上方空档 69(≈Typora 70)",
                   std::to_string(y_toc0 - y_h1),
                   std::to_string(h1h + t.block_gap / 2 + 6 + t.block_gap / 2));
      // 此文档目录 2 行(甲、乙);目录末行 → h2 = toc 下距 33 + 标题上距 3
      ok &= expect("目录:下方空档 88(≈Typora 87)",
                   std::to_string(y_h2 - y_toc0),
                   std::to_string(2 * lh + t.block_gap * 2 + 7 + t.heading_gap));

      // 分隔线(Typora hr: 2px 实心条 + margin:16px 0)
      ok &= expect("版式:分隔线外距 16", std::to_string(t.rule_gap), "16");
      pmd::Document dr = pmd::parse_markdown("# 甲\n\n---\n\n正文。\n");
      pmd::Layout layr;
      layr.build(dr, t, 600);
      int rule_h = -1;
      for (size_t i = 0; i < layr.lines().size(); ++i)
        if (dr.blocks[size_t(layr.lines()[i].block)].kind == pmd::BlockKind::Rule)
          rule_h = layr.lines()[i].height;
      ok &= expect("版式:分隔线条高 2px", std::to_string(rule_h), "2");
    }

    // 打印路径的内容带几何(回归:版心宽曾被误当布局总宽、比例换算把窗口
    // 宽度卷进来,纸上内容带跑偏/页数暴涨)。begin_print 语义:text_width
    // = 版心宽,布局总宽 = 版心 + 2×margin;带宽 = em×打印字号,钳到版心。
    {
      pmd::MdView *v = editor_->view();
      const float old_em = v->content_em();
      v->content_em(46);
      const pmd::Theme pt = mdpad::theme_for(false, 0);
      const int avail_w = 481;  // A4 版心:595pt - 2×57pt(20mm)
      const int total = v->begin_print(avail_w, pt);
      ok &= expect("打印:begin_print 总高>0", total > 0 ? "1" : "0", "1");
      const pmd::Layout &ly = v->layout();
      // 46em×16pt = 736 > 481 → 占满版心
      ok &= expect("打印:46em 超版心→占满(content_x=margin)",
                   std::to_string(ly.content_x()), std::to_string(pt.margin));
      ok &= expect("打印:带宽=版心宽", std::to_string(ly.content_w()),
                   std::to_string(avail_w));
      int maxr = 0, minx = 1 << 30;
      for (const pmd::Line &ln : ly.lines()) {
        if (ln.right > maxr) maxr = ln.right;
        if (ln.x < minx) minx = ln.x;
      }
      ok &= expect("打印:行右缘 ≤ margin+版心",
                   std::to_string(maxr <= pt.margin + avail_w ? 1 : 0), "1");
      ok &= expect("打印:行左缘 ≥ margin",
                   std::to_string(minx >= pt.margin ? 1 : 0), "1");
      // 小字号:46em×10pt = 460 < 481 → 带缩窄并在版心内居中
      const pmd::Theme pt10 = mdpad::theme_for(false, -6);  // 16-6 = 10pt
      v->end_print();
      v->begin_print(avail_w, pt10);
      const int bw10 = 460;
      ok &= expect("打印:10pt 时带宽 460", std::to_string(v->layout().content_w()),
                   std::to_string(bw10));
      ok &= expect("打印:10pt 带版心内居中",
                   std::to_string(v->layout().content_x()),
                   std::to_string(pt10.margin + (avail_w - bw10) / 2));
      v->end_print();
      v->content_em(old_em);

      // 渲染真实页面并断言非空(回归:预览页曾整页空白——render 时
      // position() 挪控件触发 resize→relayout,打印布局被屏幕布局顶掉,
      // 内容带跑到屏幕居中坐标、纸张裁剪区外)
      editor_->new_document("# 标题\n\n正文段落,足够长以便折行,再多写一些文字。\n");
      v->begin_print(avail_w, pt);
      v->position(v->x() + 29, v->y() + 57);  // 模拟 render_print_page 对齐版心
      ok &= expect("打印:position 挪动后仍是打印布局(带宽不变)",
                   std::to_string(v->layout().content_w()), std::to_string(avail_w));
      {
        Fl_Image_Surface surf(595, 842);
        Fl_Surface_Device::push_current(&surf);
        fl_color(FL_WHITE);
        fl_rectf(0, 0, 595, 842);
        const int sx = v->x(), sy = v->y();
        v->position(0, 0);  // 版心左上(测试里 ml=mt=0)
        v->draw_print_page(0, 481);
        v->position(sx, sy);
        Fl_Surface_Device::pop_current();
        Fl_RGB_Image *img = surf.image();
        int dark = 0;
        if (img && img->d() == 3) {
          const uchar *p = img->array;
          for (int i = 0; i < img->w() * img->h(); ++i)
            if (p[i * 3] + p[i * 3 + 1] + p[i * 3 + 2] < 400) ++dark;
        }
        std::fprintf(stderr, "[dbg] print render dark=%d img=%p d=%d\n",
                     dark, (void *)img, img ? img->d() : -1);
        ok &= expect("打印:渲染页非空(墨点>500)", dark > 500 ? "1" : "0", "1");
        delete img;
      }
      v->end_print();
    }
  }

  // 代码着色:四类 run 出现,且字符映射不受影响(直接问 Layout,不走鼠标)
  {
    pmd::Document d = pmd::parse_markdown(
        "```cpp\n"
        "// demo comment\n"
        "int n = 42;\n"
        "const char *s = \"hello world\";\n"
        "```\n"
        "正文。\n");
    pmd::Theme t;
    pmd::Layout lay;
    lay.build(d, t, 600);
    bool kw = false, str = false, cmt = false, num = false;
    std::string kw_text, str_text;
    for (size_t i = 0; i < lay.lines().size(); ++i)
      for (const pmd::Run &r : lay.lines()[i].runs) {
        if (!((r.style & pmd::STYLE_HL_KW) | (r.style & pmd::STYLE_HL_STR) |
              (r.style & pmd::STYLE_HL_CMT) | (r.style & pmd::STYLE_HL_NUM)))
          continue;
        const pmd::Span &sp =
            d.blocks[size_t(r.ref.block)].spans[size_t(r.ref.span)];
        const std::string txt = sp.text.substr(size_t(r.off), size_t(r.len));
        if (r.style & pmd::STYLE_HL_KW && !kw) { kw = true; kw_text = txt; }
        if (r.style & pmd::STYLE_HL_STR && !str) { str = true; str_text = txt; }
        if (r.style & pmd::STYLE_HL_CMT) cmt = true;
        if (r.style & pmd::STYLE_HL_NUM) num = true;
      }
    ok &= expect("着色:关键字 run(int)", kw ? kw_text : "", "int");
    ok &= expect("着色:字符串 run(\"hello world\")", str ? str_text : "", "\"hello world\"");
    ok &= expect("着色:注释存在", cmt ? "1" : "0", "1");
    ok &= expect("着色:数字存在", num ? "1" : "0", "1");
  }

  // 上下标 + 脚注 + front matter + 任务勾选(四个小特性,布局/编辑全链路)
  {
    pmd::MdView *v = editor_->view();

    // 上标/下标:run 存在、dy 方向正确(上标抬、下标压)
    {
      int sup = 0, sub = 0, sup_dy = 1, sub_dy = -1;
      editor_->new_document("x^2^ 与 H~2~O\n");
      const pmd::Layout &lay = v->layout();
      for (const pmd::Line &l : lay.lines())
        for (const pmd::Run &r : l.runs) {
          if (r.style & pmd::STYLE_SUP) { sup = 1; sup_dy = r.dy; }
          if (r.style & pmd::STYLE_SUB) { sub = 1; sub_dy = r.dy; }
        }
      ok &= expect("上下标:上标 run", std::to_string(sup), "1");
      ok &= expect("上下标:下标 run", std::to_string(sub), "1");
      ok &= expect("上下标:上标抬高", std::to_string(sup_dy < 0 ? 1 : 0), "1");
      ok &= expect("上下标:下标压低", std::to_string(sub_dy > 0 ? 1 : 0), "1");
    }

    // 脚注:引用合成序号(小号灰显),定义区带「N. 」前缀
    {
      bool ref = false, def = false;
      editor_->new_document("正文[^1]。\n\n更多[^note]。\n\n[^1]: 注一内容\n\n[^note]: 注二\n");
      const pmd::Layout &lay = v->layout();
      for (const pmd::Line &l : lay.lines())
        for (const pmd::Run &r : l.runs) {
          const pmd::Span &sp =
              v->document().blocks[size_t(r.ref.block)].spans[size_t(r.ref.span)];
          const std::string t = sp.text.substr(size_t(r.off), size_t(r.len));
          if ((r.style & pmd::STYLE_SUP) && t == "1") ref = true;
          if ((r.style & pmd::STYLE_DIM) && (t == "1. " || t == "2. ")) def = true;
        }
      ok &= expect("脚注:引用合成序号", ref ? "1" : "0", "1");
      ok &= expect("脚注:定义区带前缀", def ? "1" : "0", "1");
    }

    // front matter:首块是 yaml 代码块,内容 1:1 映射源码,后面正常解析
    {
      editor_->new_document("---\ntitle: 测试\n---\n\n# 正文\n");
      const pmd::Block &b = v->document().blocks.front();
      ok &= expect("front matter:首块 yaml 代码块",
                   std::string(b.kind == pmd::BlockKind::Code ? "code" : "other") +
                       "/" + b.info,
                   "code/yaml");
      const bool mapped = b.spans.size() >= 3 &&
                          b.spans[1].text == "title: 测试\n" &&
                          b.spans[1].src_off == 4;
      ok &= expect("front matter:内容映射", mapped ? "1" : "0", "1");
      // 后面可能隔 ghost 空行块,任意位置有 Heading 即可
      bool body_ok = false;
      for (const pmd::Block &bb : v->document().blocks)
        if (bb.kind == pmd::BlockKind::Heading) { body_ok = true; break; }
      ok &= expect("front matter:正文仍解析", body_ok ? "1" : "0", "1");
    }

    // 任务列表:方框命中翻转勾选(可撤销)
    {
      editor_->new_document("- [ ] 待办甲\n- [x] 待办乙\n");
      const pmd::Layout &lay = v->layout();
      const std::vector<pmd::Line> &L = lay.lines();
      // 找第一个任务项的首行,取它方框中心
      int cx = -1, cy = -1, blk0 = -1;
      for (size_t i = 0; i < L.size(); ++i) {
        const pmd::Line &l = L[i];
        if (l.block < 0 || !v->document().blocks[size_t(l.block)].task) continue;
        if (i > 0 && L[i - 1].block == l.block) continue;
        if (l.runs.empty()) continue;
        const int s = 11;
        cx = l.runs.front().x - 9 - s + s / 2;
        cy = l.baseline - s + 1 + s / 2;
        blk0 = l.block;
        break;
      }
      ok &= expect("任务:找到首项方框", cx >= 0 ? "1" : "0", "1");
      // 光标在块 0 时它是 reveal 块(显示源码原文,方框不画也不响应)——
      // 把光标挪到文末再测命中
      v->set_caret_offset(int(v->source().size()));
      int soff = -1, hitblk = -1;
      ok &= expect("任务:方框命中",
                   v->task_box_at(cx, cy, &hitblk, &soff) ? "1" : "0", "1");
      ok &= expect("任务:命中就是首项", std::to_string(hitblk), std::to_string(blk0));
      ok &= expect("任务:点击翻转勾选", v->toggle_task_at(cx, cy) ? "1" : "0", "1");
      ok &= expect("任务:源码已变 [x]", v->source(), "- [x] 待办甲\n- [x] 待办乙\n");
      v->undo();
      ok &= expect("任务:可撤销", v->source(), "- [ ] 待办甲\n- [x] 待办乙\n");
      // 点第二个项的方框(不同块)才算命中;同一行框外不算
      const bool outside = v->task_box_at(cx, cy + 60, &hitblk, &soff) &&
                           hitblk != blk0;
      ok &= expect("任务:框外不误伤", outside ? "1" : "0", "0");
    }

    // emoji 短代码::name: 换成 emoji 自包含 span,时间/未知名不受影响
    {
      editor_->new_document("欢呼 :tada: 与 :fire:,时间 10:30 不变\n");
      const pmd::Document &d = v->document();
      int n_emoji = 0, n_bad = 0;
      int off_tada = -1, off_fire = -1;
      for (const pmd::Block &b : d.blocks)
        for (const pmd::Span &sp : b.spans) {
          if (!(sp.style & pmd::STYLE_EMOJI)) continue;
          ++n_emoji;
          // 源码区间必须原样含两个冒号(自包含 span 的映射契约)
          if (sp.src_off < 0 || sp.src_exact ||
              d.source.substr(size_t(sp.src_off), size_t(sp.src_len)) !=
                  (sp.text == "\xF0\x9F\x8E\x89" ? ":tada:"
                                                 : sp.text == "\xF0\x9F\x94\xA5"
                                                       ? ":fire:"
                                                       : "??"))
            ++n_bad;
          if (sp.text == "\xF0\x9F\x8E\x89") off_tada = sp.src_off;
          if (sp.text == "\xF0\x9F\x94\xA5") off_fire = sp.src_off;
        }
      ok &= expect("emoji:短代码替换 2 处", std::to_string(n_emoji), "2");
      ok &= expect("emoji:span 映射回源码冒号整体", std::to_string(n_bad), "0");
      ok &= expect("emoji:tada 源码位置", std::to_string(off_tada), "7");
      ok &= expect("emoji:fire 源码位置", std::to_string(off_fire), "18");
      // 排版:emoji run 存在,且主题的 emoji 字体已注册为 Segoe UI Emoji
      bool run_emoji = false;
      for (const pmd::Line &l : v->layout().lines())
        for (const pmd::Run &r : l.runs)
          if (r.style & pmd::STYLE_EMOJI) run_emoji = true;
      ok &= expect("emoji:排版 run 存在", run_emoji ? "1" : "0", "1");
      ok &= expect("emoji:主题字体已指向 FREE_FONT",
                   std::to_string(int(v->layout().theme().emoji_font)),
                   std::to_string(int(FL_FREE_FONT)));

      // 大小写不敏感;未知名、时间一律保持原样
      editor_->new_document(":TADA: :nope_not_an_emoji: 10:30\n");
      int tada2 = 0;
      for (const pmd::Block &b : v->document().blocks)
        for (const pmd::Span &sp : b.spans)
          if (sp.style & pmd::STYLE_EMOJI && sp.text == "\xF0\x9F\x8E\x89")
            ++tada2;
      ok &= expect("emoji:大小写不敏感", std::to_string(tada2), "1");
      ok &= expect("emoji:未知名原样保留", v->source().find(":nope_not_an_emoji:") !=
                                               std::string::npos
                                               ? "1"
                                               : "0",
                   "1");
      // 行内代码里不替换
      editor_->new_document("代码 `:tada:` 原样\n");
      bool code_raw = false;
      for (const pmd::Block &b : v->document().blocks)
        for (const pmd::Span &sp : b.spans)
          if (sp.style & pmd::STYLE_CODE && sp.text == ":tada:") code_raw = true;
      ok &= expect("emoji:行内代码不替换", code_raw ? "1" : "0", "1");
      // 导出 HTML 也是 emoji 字符
      const std::string html = pmd::markdown_to_html("hi :smile:\n");
      ok &= expect("emoji:HTML 导出含 😄",
                   html.find("\xF0\x9F\x98\x84") != std::string::npos ? "1" : "0",
                   "1");
      ok &= expect("emoji:HTML 导出不含短代码",
                   html.find(":smile:") == std::string::npos ? "1" : "0", "1");
    }
  }

  // 代码格式化(重排缩进):花括号计数跳过字符串/注释,走 replace_range 可撤销
  {
    pmd::MdView *v = editor_->view();
    const std::string orig = "```cpp\nint main() {\nx = \"a}b\";  // } 忽略\n"
                             "  return 0;\n}\n```\n正文\n";
    editor_->new_document(orig.c_str());
    v->format_code_block(0);
    ok &= expect("格式化:重排缩进,字符串/注释里的括号不计数", v->source(),
                 "```cpp\nint main() {\n    x = \"a}b\";  // } 忽略\n"
                 "    return 0;\n}\n```\n正文\n");
    ok &= expect("格式化:光标回块内容起点",
                 std::to_string(v->caret_offset()),
                 std::to_string(int(std::strlen("```cpp\n"))));
    v->undo();
    ok &= expect("格式化:可撤销", v->source(), orig);

    // JSON 多行重排
    editor_->new_document("```json\n{\n\"a\": [\n1,\n2\n]\n}\n```\n");
    v->format_code_block(0);
    ok &= expect("格式化:JSON 缩进", v->source(),
                 "```json\n{\n    \"a\": [\n        1,\n        2\n    ]\n}\n```\n");
  }

  // 外部工具语言:支持与否跟 PATH 探测一致,支持时输出必须精确
  {
    pmd::MdView *v = editor_->view();
    const bool py_ok = pmd::code_format_supported("python");
    editor_->new_document("```python\ndef main():\n    x=1\n    print(x)\n```\n");
    v->format_code_block(0);
    if (py_ok) {
      // ruff/black 对这段的输出一致:= 两侧补空格,其余原样
      ok &= expect("格式化:python(外部工具)", v->source(),
                   "```python\ndef main():\n    x = 1\n    print(x)\n```\n");
    } else {
      ok &= expect("格式化:python 无工具原文返回", v->source(),
                   "```python\ndef main():\n    x=1\n    print(x)\n```\n");
    }

    const bool go_ok = pmd::code_format_supported("go");
    editor_->new_document(
        "```go\npackage main\nfunc main() {\nx := 1\n_ = x\n}\n```\n");
    v->format_code_block(0);
    if (go_ok) {
      // gofmt:package 后补空行,缩进用 tab(它的一真法式)
      ok &= expect("格式化:go(gofmt)", v->source(),
                   "```go\npackage main\n\nfunc main() {\n\tx := 1\n\t_ = x\n}\n```\n");
    } else {
      ok &= expect("格式化:go 无工具原文返回", v->source(),
                   "```go\npackage main\nfunc main() {\nx := 1\n_ = x\n}\n```\n");
    }
  }

  // 写作宽度(内容带):排版区间收窄并水平偏移,表格跟随带宽;打印由
  // begin_print 套同一宽度(按打印字号换算),走快照视觉验证
  {
    pmd::Document doc = pmd::parse_markdown("正文一行\n\n| a | b |\n| --- | --- |\n| 1 | 2 |\n");
    pmd::Theme t;
    pmd::Layout lay;
    lay.build(doc, t, 800);
    ok &= expect("写作宽度:默认占满版心",
                 std::to_string(lay.content_w()), std::to_string(800 - 2 * t.margin));
    lay.content_band(170, 660);
    lay.build(doc, t, 800);
    ok &= expect("写作宽度:带宽生效", std::to_string(lay.content_w()), "660");
    int px = -1;
    for (size_t i = 0; i < lay.lines().size(); ++i) {
      const pmd::Line &ln = lay.lines()[i];
      if (ln.block == 0 && !ln.runs.empty()) { px = ln.runs.front().x; break; }
    }
    ok &= expect("写作宽度:段落起点=带左缘", std::to_string(px), "170");
    // 带位置变化(拖窗口)必须让行重排:几何指纹要混 band x,否则复用旧行,
    // 文字留在旧带坐标、背景画在新位置,分家
    lay.content_band(210, 660);
    lay.build(doc, t, 800);
    for (size_t i = 0; i < lay.lines().size(); ++i) {
      const pmd::Line &ln = lay.lines()[i];
      if (ln.block == 0 && !ln.runs.empty()) { px = ln.runs.front().x; break; }
    }
    ok &= expect("写作宽度:带位置变化行重排", std::to_string(px), "210");
    // geom.x1 是最后一条竖线的 x,不含 1px 边线本身
    ok &= expect("写作宽度:表格跟随带宽",
                 std::to_string(lay.tables().empty()
                                    ? -1
                                    : lay.tables().back().x1 - lay.tables().back().x0),
                 "659");
    lay.content_band(-1, 0);
    lay.build(doc, t, 800);
    ok &= expect("写作宽度:恢复占满",
                 std::to_string(lay.content_w()), std::to_string(800 - 2 * t.margin));
    ok &= expect("写作宽度:档位表默认 46em",
                 std::to_string(int(write_em_for_preset(1) * 100 + 0.5f)), "4600");
  }

  // 软换行 = 强制换行(Typora 同款):源码两行紧挨渲染成两行,不再连成一行
  {
    pmd::Document doc = pmd::parse_markdown("甲乙\n丙丁\n");
    const pmd::Block &b0 = doc.blocks[size_t(0)];
    std::string t;
    for (size_t i = 0; i < b0.spans.size(); ++i) t += b0.spans[i].text;
    ok &= expect("软换行：块文本保留换行",
                 t.find("甲乙\n丙丁") != std::string::npos ? "1" : "0", "1");
    pmd::Layout lay;
    lay.build(doc, pmd::Theme(), 600);
    int n0 = 0;
    for (size_t i = 0; i < lay.lines().size(); ++i)
      if (lay.lines()[i].block == 0) ++n0;
    ok &= expect("软换行:渲染成两行紧挨", std::to_string(n0), "2");

    // 行距 CSS 语义:目录行/表格行/空行 = 字号 × leading,与正文行一致——
    // 之前按 (asc+desc)×leading,雅黑内置行距让目录比正文肥一圈
    pmd::Document doc3 = pmd::parse_markdown(
        "# 甲\n\n[toc]\n\n## 乙\n\n正文行。\n\n| a | b |\n| --- | --- |\n| 1 | 2 |\n");
    pmd::Layout lay3;
    lay3.build(doc3, pmd::Theme(), 600);
    int body_h = 0, toc_h = 0, tbl_h = 0;
    for (size_t i = 0; i < lay3.lines().size(); ++i) {
      const pmd::Line &ln = lay3.lines()[i];
      const pmd::Block &b3 = doc3.blocks[size_t(ln.block)];
      if (b3.kind == pmd::BlockKind::Paragraph && !b3.ghost && body_h == 0)
        body_h = ln.height;
      if (ln.toc_target >= 0 && toc_h == 0) toc_h = ln.height;
      if (b3.kind == pmd::BlockKind::Table && ln.in_table && tbl_h == 0) tbl_h = ln.height;
    }
    const int want_h = int(pmd::Theme().base_size * pmd::Theme().line_leading + 0.5f);
    ok &= expect("行距:目录行=字号×1.6", std::to_string(toc_h), std::to_string(want_h));
    ok &= expect("行距:表格行=字号×1.6", std::to_string(tbl_h), std::to_string(want_h));
    ok &= expect("行距:正文行=字号×1.6", std::to_string(body_h), std::to_string(want_h));
  }

  // [TOC]：目录排版 + 点击命中（不走鼠标，直接问 Layout）
  {
    pmd::Document doc = pmd::parse_markdown("# 甲\n\n[toc]\n\n## 乙\n\n正文\n");
    pmd::Layout lay;
    lay.build(doc, pmd::Theme(), 600);

    int toc_lines = 0;
    int first_target = -1;
    int fx = 0, fy = 0, fh = 0;
    for (size_t i = 0; i < lay.lines().size(); ++i) {
      const pmd::Line &ln = lay.lines()[i];
      if (ln.toc_target < 0) continue;
      ++toc_lines;
      if (toc_lines == 1) {
        first_target = ln.toc_target;
        fx = ln.x;
        fy = ln.y;
        fh = ln.height;
      }
    }
    ok &= expect("TOC：目录行数 = 标题数", std::to_string(toc_lines), "2");
    // 标题块下标从文档里动态找（默认解析会为空行产生 ghost 块，别硬编码）
    int h1_blk = -1, h2_blk = -1;
    for (size_t i = 0; i < doc.blocks.size(); ++i) {
      if (doc.blocks[i].kind != pmd::BlockKind::Heading) continue;
      if (doc.blocks[i].level == 1 && h1_blk < 0) h1_blk = int(i);
      if (doc.blocks[i].level == 2 && h2_blk < 0) h2_blk = int(i);
    }
    ok &= expect("TOC：目录行数 = 标题数", std::to_string(toc_lines), "2");
    ok &= expect("TOC：首条目标", std::to_string(first_target), std::to_string(h1_blk));
    ok &= expect("TOC：点击首条命中标题块",
                 std::to_string(lay.toc_target_at(fx + 2, fy + fh / 2)),
                 std::to_string(h1_blk));
    // 第二条目录行（乙）要命中第二个标题块
    int second_target = -1, sy = 0, sh = 0;
    for (size_t i = 0; i < lay.lines().size(); ++i) {
      const pmd::Line &ln = lay.lines()[i];
      if (ln.toc_target == h2_blk) {
        second_target = ln.toc_target;
        sy = ln.y;
        sh = ln.height;
        break;
      }
    }
    ok &= expect("TOC：次条目标", std::to_string(second_target), std::to_string(h2_blk));
    ok &= expect("TOC：点击次条命中标题块",
                 std::to_string(lay.toc_target_at(fx + 2, sy + sh / 2)),
                 std::to_string(h2_blk));
    // 表格、正文区域不该误报
    ok &= expect("TOC：目录外区域不命中",
                 std::to_string(lay.toc_target_at(fx + 2, 0)), "-1");

    // 无标题文档：[TOC] 退回普通段落（原文可见），目录行数 0
    pmd::Document doc2 = pmd::parse_markdown("[toc]\n\n正文\n");
    pmd::Layout lay2;
    lay2.build(doc2, pmd::Theme(), 600);
    int n2 = 0;
    for (size_t i = 0; i < lay2.lines().size(); ++i)
      if (lay2.lines()[i].toc_target >= 0) ++n2;
    ok &= expect("TOC：无标题不生成目录行", std::to_string(n2), "0");
    std::string vis;
    for (size_t i = 0; i < lay2.lines().size(); ++i)
      for (size_t k = 0; k < lay2.lines()[i].runs.size(); ++k) {
        const pmd::Run &r = lay2.lines()[i].runs[k];
        const pmd::Span *sp = pmd::resolve_span(doc2, r.ref);
        if (sp) vis += sp->text.substr(size_t(r.off), size_t(r.len));
      }
    ok &= expect("TOC：无标题时 [toc] 原文可见",
                 vis.find("[toc]") != std::string::npos ? "1" : "0", "1");
  }

  // ---- Ctrl+N：新建空白 tab，放最后（new_doc 切 tab，别污染前面的
  // tab 计数断言和 editor_/v 绑定）----
  {
    const int tabs_before = int(tabs_.size());
    new_doc();
    v = editor_->view();  // new_doc 开了新 tab，重新绑定
    ok &= expect("新建是空白文档", v->source(), "");
    ok &= expect("新建页初始不脏", editor_->dirty() ? "1" : "0", "0");
    editor_->insert_at_caret("字");
    ok &= expect("新建页改了才脏", editor_->dirty() ? "1" : "0", "1");
    editor_->dirty(false);  // 还原，别让后续 close_tab 弹保存框卡住自检
    ok &= expect("新建后 tab 数 +1", std::to_string(tabs_.size()),
                 std::to_string(tabs_before + 1));
    new_doc();  // 未命名状态下再新建：照样出新 tab（之前复用欢迎 tab，看似没反应）
    v = editor_->view();
    ok &= expect("连续新建再 +1", std::to_string(tabs_.size()),
                 std::to_string(tabs_before + 2));
  }

  // ---- 启动欢迎页：temp 真文件，与新建彻底隔离（放最后，会动 tab 结构）----
  {
    // 前面各段测试会留下脏 tab（undo/格式化这类编辑不清理 dirty），而
    // close_tab 对脏 tab 会弹模态保存框卡死自检——先统一清脏再收拢。
    for (size_t i = 0; i < tabs_.size(); ++i) tabs_[i]->dirty(false);
    while (tabs_.size() > 1) close_tab(int(tabs_.size()) - 1);
    editor_->new_document("");  // 归零成干净空白，作为 open_startup 的落点
    open_startup();
    ok &= expect("启动欢迎来自 temp 文件",
                 editor_->path().find("欢迎.md") != std::string::npos ? "1" : "0", "1");
    ok &= expect("欢迎内容来自文件",
                 editor_->view()->source().rfind("# 欢迎用 mdpad", 0) == 0 ? "1" : "0", "1");
    ok &= expect("欢迎页不脏", editor_->dirty() ? "1" : "0", "0");
    editor_->insert_at_caret("试");  // 欢迎页是普通文档：改了就脏，关窗照常提示保存
    ok &= expect("欢迎页改动标脏", editor_->dirty() ? "1" : "0", "1");
    editor_->dirty(false);  // 还原，别让下面的 close_tab 弹保存框卡住自检
    // 唯一 tab 是欢迎页（有路径）：blank_tab 必须返回 -1，不会被当空白复用
    ok &= expect("欢迎 tab 不被当空白复用", blank_tab() == -1 ? "1" : "0", "1");
    // 注意：close_tab 关光最后一个会立刻补一个空白 tab，tabs_ 永不为空，
    // 不能写 while(!tabs_.empty())——直接关最后一个即可。
    close_tab(0);
    ok &= expect("关光所有 tab 后是空白新建",
                 editor_->path().empty() && editor_->view()->source().empty() ? "1" : "0", "1");
  }

  // ---- 复制含 reveal 标记：粗体收尾的 ** 之前是「零字符装饰」，复制不到；
  // ---- 现在 copy_selection 放源码切片，整行/选到行尾都要带上标记
  {
    const char *cases[] = {
        // 粗体一直包到行尾：收尾 ** 是块尾装饰
        "- 数值与字符串字段无数据时返回 `null`，**不返回 0 或空字符串**\n",
        // 行尾不成对的 **：字面量文本
        "- 数值与字符串字段无数据时返回 `null`，**不返回 0** 或空字符串**\n",
    };
    for (int ci = 0; ci < 2; ++ci) {
      editor_->new_document(cases[ci]);
      pmd::MdView *v = editor_->view();
      const std::string raw = std::string(cases[ci]);
      const std::string line = raw.substr(0, raw.size() - 1);  // 去掉行尾 \n
      v->select_all();
      int a = 0, z = 0;
      ok &= expect("copy-src: 选区源码范围可得",
                   v->selection_source_range(&a, &z) ? "1" : "0", "1");
      ok &= expect(ci == 0 ? "copy-src: 整行含收尾 **（块尾装饰）"
                           : "copy-src: 整行含行尾字面量 **",
                   v->source().substr(size_t(a), size_t(z - a)), line);
      // 拖选到行尾（光标在最后一个字符之后）同样要带上
      v->set_caret_offset(0);
      v->set_caret_offset(int(raw.size()) - 1, true);
      ok &= expect("copy-src: 拖选到行尾含 **",
                   [&] {
                     int a2 = 0, z2 = 0;
                     return v->selection_source_range(&a2, &z2)
                                ? v->source().substr(size_t(a2), size_t(z2 - a2))
                                : std::string();
                   }(),
                   line);  // 起点在块首（ch=0），标记一并带上
    }
    editor_->new_document();
  }

  std::fprintf(stderr, ok ? "== 格式自检全部通过 ==\n" : "== 格式自检有失败 ==\n");
  return ok;
}

// ------------------------------------------------------------------ 事件

#ifdef _WIN32

// 单实例 IPC：第二实例把文件路径用 WM_COPYDATA 发过来。FLTK 的窗口过程
// 不把原生消息转给 handle()，所以这里子类化 WndProc 接住，再用 Fl::awake
// 把 open_path 调度到事件循环里（避免在窗口过程调用栈中途改布局）。
static LONG_PTR g_old_wndproc = 0;

void AppWindow::open_from_ipc(void *ud) {
  char *path = static_cast<char *>(ud);
  if (!path) return;
  if (instance_) instance_->open_path(path);
  std::free(path);
}

static LRESULT CALLBACK mdpad_ipc_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_DROPFILES) {
    // Explorer 拖文件进来（DragAcceptFiles 回退路径，见 install_ipc）。
    // 只收 Markdown，交给事件循环 open_path——和菜单「打开」同一入口。
    HDROP hd = reinterpret_cast<HDROP>(wp);
    const UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < n; ++i) {
      wchar_t wbuf[1024];
      if (DragQueryFileW(hd, i, wbuf, UINT(sizeof wbuf / sizeof wbuf[0] - 1)) <= 0) continue;
      wbuf[sizeof wbuf / sizeof wbuf[0] - 1] = 0;
      char u8[4096];
      const int m = fl_utf8fromwc(u8, sizeof u8 - 1, wbuf, unsigned(wcslen(wbuf)));
      if (m <= 0) continue;
      u8[m] = 0;
      if (mdpad_dropped_path(u8, m).empty()) continue;  // 非 Markdown / 打不开
      char *s = static_cast<char *>(std::malloc(std::strlen(u8) + 1));
      if (!s) continue;
      std::strcpy(s, u8);
      Fl::awake(AppWindow::open_from_ipc, s);
    }
    DragFinish(hd);
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
    return 0;
  }
  if (msg == WM_COPYDATA) {
    const COPYDATASTRUCT *cds = reinterpret_cast<COPYDATASTRUCT *>(lp);
    if (cds && cds->dwData == 0x4D445031) {  // 'MDP1'：带路径，开 tab
      if (cds->lpData && cds->cbData) {
        char *s = static_cast<char *>(std::malloc(size_t(cds->cbData) + 1));
        if (s) {
          std::memcpy(s, cds->lpData, cds->cbData);
          s[cds->cbData] = 0;
          Fl::awake(AppWindow::open_from_ipc, s);
        }
      }
      // 顺手把窗口拉到前台（第二实例发消息前已 AllowSetForegroundWindow）
      if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
      SetForegroundWindow(hwnd);
      return TRUE;
    }
  }
  return CallWindowProc(reinterpret_cast<WNDPROC>(g_old_wndproc), hwnd, msg, wp, lp);
}

void AppWindow::install_ipc() {
  HWND hwnd = fl_xid(this);
  if (!hwnd) return;
  g_old_wndproc = SetWindowLongPtrW(hwnd, GWLP_WNDPROC,
                                   reinterpret_cast<LONG_PTR>(mdpad_ipc_wndproc));
  // 拖放改走经典 WM_DROPFILES：FLTK 的 OLE 拖放目标在本构建下收不到
  // 「松手」（DragEnter/DragOver 一直回调，Drop/Leave 永不触发），撤掉它，
  // 用 Explorer 对 DragAcceptFiles 窗口的回退路径，稳定。
  RevokeDragDrop(hwnd);
  DragAcceptFiles(hwnd, TRUE);
}

#else

void AppWindow::install_ipc() {}

#endif


int AppWindow::handle(int e) {
  switch (e) {
    case FL_MOVE:
    case FL_ENTER: {
      // 大纲栏右缘拖拽手柄:光标变左右箭头。只有真在手柄上才截留,
      // 其余全部放行给子控件(编辑器 hover 链接、tab 悬停等不受干扰)
      if (!side_drag_ && sidebar_visible_ &&
          over_sidebar_edge(Fl::event_x(), Fl::event_y())) {
        cursor(FL_CURSOR_WE, FL_CURSOR_DEFAULT);
        return 1;
      }
      if (Fl::belowmouse() == this) cursor(FL_CURSOR_DEFAULT);
      break;
    }
    case FL_LEAVE:
      cursor(FL_CURSOR_DEFAULT);
      break;
    case FL_PUSH: {
      if (sidebar_visible_ &&
          over_sidebar_edge(Fl::event_x(), Fl::event_y())) {
        if (Fl::event_button() == 1) {
          if (Fl::event_clicks()) {  // 双击手柄恢复默认宽
            set_sidebar_width(kSideDefaultW);
            prefs_.set("side_w", side_w_);
            return 1;
          }
          side_drag_ = true;
          side_drag_dx_ = Fl::event_x() - side_w_;  // 手柄右缘 = side_w_
          Fl::grab(this);
          cursor(FL_CURSOR_WE, FL_CURSOR_DEFAULT);
          return 1;
        }
      }
      break;
    }
    case FL_DRAG: {
      if (side_drag_) {
        set_sidebar_width(Fl::event_x() - side_drag_dx_);
        cursor(FL_CURSOR_WE, FL_CURSOR_DEFAULT);
        if (std::getenv("PMD_IME_LOG"))
          std::fprintf(stderr, "[side] drag -> %d\n", side_w_);
        return 1;
      }
      break;
    }
    case FL_RELEASE: {
      if (side_drag_) {
        side_drag_ = false;
        Fl::grab(nullptr);
        prefs_.set("side_w", side_w_);
        return 1;
      }
      break;
    }
    case FL_DND_ENTER:
    case FL_DND_DRAG:
    case FL_DND_LEAVE:
    case FL_DND_RELEASE:
      return 1;
    case FL_PASTE: {
      // 拖放落点不在编辑区时窗口兜底：拿到路径走 open_path，
      // 和菜单「打开」最终是同一个入口
      const std::string p = mdpad_dropped_path(Fl::event_text(), Fl::event_length());
      if (!p.empty()) {
        open_path(p);
        return 1;
      }
      break;
    }
    case FL_SHORTCUT: {
      // 菜单接不住的组合：Ctrl+Tab 前后切换 tab（FLTK 菜单 shortcut 里
      // Tab 会被文本导航语义干扰，放在窗口级处理最稳）
      if (Fl::event_key() == FL_Tab && Fl::event_state(FL_COMMAND)) {
        if (tabs_.size() > 1) {
          const int dir = Fl::event_state(FL_SHIFT) ? -1 : 1;
          switch_to((cur_ + dir + int(tabs_.size())) % int(tabs_.size()));
        }
        return 1;
      }
      if (Fl::event_key() == 'w' && Fl::event_state(FL_COMMAND)) {
        close_tab(cur_);
        return 1;
      }
      break;
    }
    default:
      break;
  }
  return Fl_Double_Window::handle(e);
}

void AppWindow::cb_tick(void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  self->autosave_tick();
  self->update_status();
  Fl::repeat_timeout(0.3, cb_tick, v);
}

/// 停手两秒、文档有名字、又有改动，就悄悄存一次。没名字的（未命名）不存——
/// 不该替用户决定往哪儿写。
void AppWindow::autosave_tick() {
  if (!autosave_) return;
  if (now_sec() - last_change_ < 2.0) return;
  // 所有脏且已保存过路径的 tab 都静默保存（后台 tab 不接收输入，
  // 停手 2 秒的判定对它们同样成立）
  bool changed = false;
  for (EditorPane *p : tabs_) {
    if (!p->dirty() || !p->can_save()) continue;
    std::string err;
    if (p->save(&err)) changed = true;
  }
  if (changed) {
    update_title();
    update_status();
  }
}

void AppWindow::cb_find_bar(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->show_find(false);
}

void AppWindow::cb_replace_bar(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->show_find(true);
}

void AppWindow::cb_autosave(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  self->autosave_ = !self->autosave_;
  if (self->idx_autosave_ >= 0)
    self->menu_->mode(self->idx_autosave_,
                      FL_MENU_TOGGLE | (self->autosave_ ? FL_MENU_VALUE : 0));
}

// ------------------------------------------------------------------ 回调

void AppWindow::cb_new(Fl_Widget *, void *v) { static_cast<AppWindow *>(v)->new_doc(); }
void AppWindow::cb_open(Fl_Widget *, void *v) { static_cast<AppWindow *>(v)->open_dialog(); }
void AppWindow::cb_save(Fl_Widget *, void *v) { static_cast<AppWindow *>(v)->save(); }
void AppWindow::cb_save_as(Fl_Widget *, void *v) { static_cast<AppWindow *>(v)->save_as(); }
void AppWindow::cb_close_tab(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->close_tab(static_cast<AppWindow *>(v)->cur_);
}
void AppWindow::cb_quit(Fl_Widget *, void *v) { static_cast<AppWindow *>(v)->quit(); }

void AppWindow::cb_recent(Fl_Widget *, void *v) {
  if (!instance_) return;
  instance_->pick_recent(int(reinterpret_cast<intptr_t>(v)));
}

void AppWindow::cb_undo(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->editor_->view()->undo();
}
void AppWindow::cb_redo(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->editor_->view()->redo();
}
void AppWindow::cb_cut(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->editor_->view()->cut_selection();
}
void AppWindow::cb_copy(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->editor_->view()->copy_selection();
}
void AppWindow::cb_paste(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->editor_->view()->paste_clipboard();
}
void AppWindow::cb_select_all(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->editor_->view()->select_all();
}

void AppWindow::cb_fmt(Fl_Widget *, void *v) {
  if (!instance_) return;
  instance_->editor_->apply_format(static_cast<Fmt>(static_cast<int>(reinterpret_cast<intptr_t>(v))));
}

void AppWindow::cb_toggle_sidebar(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->toggle_sidebar();
}

/// 菜单/按钮/快捷键共用的翻转入口；按钮回调走的是带目标态的版本
void AppWindow::toggle_sidebar() { set_sidebar_visible(!sidebar_visible_); }

void AppWindow::set_sidebar_visible(bool on) {
  if (sidebar_visible_ == on) return;
  sidebar_visible_ = on;
  if (idx_sidebar_ >= 0)
    menu_->mode(idx_sidebar_, FL_MENU_TOGGLE | (sidebar_visible_ ? FL_MENU_VALUE : 0));
  if (status_) status_->set_outline_on(on);
  layout_children();
}

void AppWindow::set_sidebar_width(int px) {
  // 下限保住标题可读;上限别把编辑区挤没(至少留 320,窗口太窄就按窗口算)
  const int lo = 160;
  const int hi = std::max(lo + 40, std::min(480, w() - 320));
  side_w_ = std::max(lo, std::min(hi, px));
  layout_children();
}

bool AppWindow::over_sidebar_edge(int cx, int cy) const {
  if (!sidebar_visible_ || !side_) return false;
  const int top = kMenuH + kToolH + kTabH;
  return cx >= side_w_ - 3 && cx <= side_w_ + 3 && cy >= top &&
         cy < h() - kStatusH;
}

void AppWindow::cb_status_outline(Fl_Widget *w, void *v) {
  // Fl_Toggle_Button 点完 value 已是新状态，直接对齐
  static_cast<AppWindow *>(v)->set_sidebar_visible(
      static_cast<Fl_Toggle_Button *>(w)->value() != 0);
}

void AppWindow::cb_status_source(Fl_Widget *w, void *v) {
  static_cast<AppWindow *>(v)->set_source_mode(
      static_cast<Fl_Toggle_Button *>(w)->value() != 0);
}

void AppWindow::set_dark(bool on) {
  dark_ = on;
  if (idx_dark_ >= 0)
    menu_->mode(idx_dark_, FL_MENU_TOGGLE | FL_MENU_DIVIDER | (dark_ ? FL_MENU_VALUE : 0));
  apply_theme();
}

void AppWindow::set_reveal(bool on) {
  reveal_ = on;
  if (idx_reveal_ >= 0)
    menu_->mode(idx_reveal_, FL_MENU_TOGGLE | (reveal_ ? FL_MENU_VALUE : 0));
  if (idx_source_ >= 0)
    menu_->mode(idx_source_, FL_MENU_TOGGLE | (source_ ? FL_MENU_VALUE : 0));
  if (idx_typewriter_ >= 0)
    menu_->mode(idx_typewriter_, FL_MENU_TOGGLE | (typewriter_ ? FL_MENU_VALUE : 0));
  if (editor_) editor_->view()->reveal_markers(reveal_);
}

void AppWindow::set_source_mode(bool on) {
  if (!editor_) return;
  if (source_ == on) return;
  source_ = on;
  if (idx_source_ >= 0)
    menu_->mode(idx_source_, FL_MENU_TOGGLE | (source_ ? FL_MENU_VALUE : 0));
  if (status_) status_->set_source_on(on);
  editor_->view()->source_mode(source_);
  // 大纲换了抽取来源：源码模式按行首的 # 认标题，行号即块下标。
  // 交给 update_status 里的 outline_dirty_ 去重建，一处逻辑两处用。
  outline_dirty_ = true;
  update_status();
  redraw();
}

void AppWindow::cb_toggle_source(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  self->set_source_mode(!self->source_);
}

void AppWindow::set_typewriter(bool on) {
  typewriter_ = on;
  if (idx_typewriter_ >= 0)
    menu_->mode(idx_typewriter_, FL_MENU_TOGGLE | (typewriter_ ? FL_MENU_VALUE : 0));
  if (editor_) editor_->view()->typewriter(typewriter_);
}

void AppWindow::cb_toggle_typewriter(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  self->set_typewriter(!self->typewriter_);
}

void AppWindow::insert_image_file(const std::string &src) {
  if (!editor_ || src.empty()) return;

  // 图片得跟文档放一起：链接是相对的，挪了窝也不会断
  const std::string doc = editor_->path();
  if (doc.empty()) {
    toast("先保存文档，图片才好放在它旁边");
    return;
  }
  std::string dir = mdpad::dir_name(doc);
  if (dir.empty()) dir = ".";

  const std::string imgdir = dir + "/images";
  std::error_code ec;
  fs::create_directories(fs::u8path(imgdir), ec);  // 已存在不算错
  if (!fs::is_directory(fs::u8path(imgdir), ec)) {
    toast("建不了 images 目录");
    return;
  }

  // 同名就加序号，不覆盖用户已有的图
  std::string name = mdpad::file_name(src);
  const size_t dot = name.find_last_of('.');
  const std::string stem = dot == std::string::npos ? name : name.substr(0, dot);
  const std::string ext = dot == std::string::npos ? std::string() : name.substr(dot);
  std::string target = imgdir + "/" + name;
  for (int n = 1; fs::exists(fs::u8path(target), ec) && n < 1000; ++n)
    target = imgdir + "/" + stem + "-" + std::to_string(n) + ext;

  fs::copy_file(fs::u8path(src), fs::u8path(target), fs::copy_options::overwrite_existing, ec);
  if (ec) {
    toast("复制图片失败");
    return;
  }

  // 链接用相对路径：Markdown 里认的是 images/xxx.png，不是绝对路径
  const std::string rel = "images/" + mdpad::file_name(target);

  // 让图片独占一个段落。Markdown 里单换行是软换行，只加一个 '\n' 的话图片会和
  // 前后的字挤进同一段——图很高，文字就被顶到图底下去，看着像错位。
  const pmd::MdView *v = editor_->view();
  const int off = v->caret_offset();
  const std::string &src_text = v->source();
  const int n = int(src_text.size());

  // 光标前面已经是「行首且上一行是空行」就不用再插空行
  const bool before_ok = off == 0 || (src_text[size_t(off - 1)] == '\n' &&
                                      (off < 2 || src_text[size_t(off - 2)] == '\n'));
  // 光标后面已经是空行同理
  const bool after_ok =
      off >= n || (src_text[size_t(off)] == '\n' && (off + 1 >= n || src_text[size_t(off + 1)] == '\n'));

  std::string ins = before_ok ? "" : "\n\n";
  ins += "![](" + rel + ")";
  ins += after_ok ? "\n" : "\n\n";

  editor_->insert_at_caret(ins);
  toast("已插入 " + rel);
}

void AppWindow::set_zoom(int steps) {
  // 档位钳住：10pt..26pt（theme_for 里还有一道，这里只是别让菜单一路点点点）
  const int z = std::max(-5, std::min(11, steps));
  if (z == zoom_) return;
  zoom_ = z;
  apply_theme();
  status_->set_zoom_pct(int(std::max(10, std::min(26, mdpad::kBaseFontSize + zoom_)) * 100.0 / mdpad::kBaseFontSize + 0.5));
  char msg[64];
  std::snprintf(msg, sizeof msg, "字号 %d pt", mdpad::kBaseFontSize + zoom_);
  toast(msg);
}

pmd::MdView *AppWindow::editor_view() const {
  return editor_ ? editor_->view() : nullptr;
}

void AppWindow::cb_zoom_in(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  self->set_zoom(self->zoom_ + 1);
}

void AppWindow::cb_zoom_out(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  self->set_zoom(self->zoom_ - 1);
}

void AppWindow::cb_zoom_reset(Fl_Widget *, void *v) {
  static_cast<AppWindow *>(v)->set_zoom(0);
}

void AppWindow::cb_zoom_pct(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  const int pct = self->status_->zoom_pct();
  // 百分比 → 字号 pt（15pt = 100%），档位钳到 10..26pt
  const int base = std::max(10, std::min(26, int(pct * 15 / 100.0 + 0.5)));
  self->set_zoom(base - 15);
}

void AppWindow::cb_toggle_reveal(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  self->set_reveal(!self->reveal_);
}

void AppWindow::cb_toggle_dark(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  self->set_dark(!self->dark_);
}

void AppWindow::apply_write_em() {
  editor_->view()->content_em(write_em_);
  // 当前档位打勾（radio）
  for (int i = 0; i < 4; ++i) {
    if (idx_write_em_[i] < 0) continue;
    const float em = write_em_for_preset(i);
    const bool on = (em == 0) ? (write_em_ == 0)
                              : (write_em_ > 0 && std::fabs(em - write_em_) < 0.01f);
    menu_->mode(idx_write_em_[i], FL_MENU_RADIO | (on ? FL_MENU_VALUE : 0));
  }
}

void AppWindow::cb_write_em(Fl_Widget *, void *v) {
  AppWindow *self = AppWindow::instance_;
  if (!self) return;
  const int preset = static_cast<int>(reinterpret_cast<intptr_t>(v));
  self->write_em_ = write_em_for_preset(preset);
  self->apply_write_em();
  self->save_prefs();
}

void AppWindow::show_about() {
  // 注意：Fl::version() 在 FLTK 1.4 里返回 double（1.3 才是 const char*），
  // 直接 "%s" 它等于把浮点数当指针解引用——之前「关于」一点就崩就是它。
  char buf[512];
  std::snprintf(buf, sizeof buf,
                "mdpad %s\n\nMarkdown 查看与编辑工具\n作者：龙五\n版权所有 © 2026 龙五\n"
                "渲染控件：pmd（fltk-pmd）\n界面：FLTK %d.%d.%d",
                MDPAD_VERSION, FL_API_VERSION / 10000, (FL_API_VERSION / 100) % 100,
                FL_API_VERSION % 100);

  // 自绘小对话框（fl_message 是纯文本，放不了可点击链接）
  Fl_Window win(420, 228, "关于 mdpad");
  win.begin();
  // 图标照抄 fl_message 的画法（白底圆 i：Times Bold 34、蓝色）
  Fl_Box icon(FL_THIN_UP_BOX, 15, 22, 50, 50, "i");
  icon.labelfont(FL_TIMES_BOLD);
  icon.labelsize(34);
  icon.color(FL_WHITE);
  icon.labelcolor(FL_BLUE);
  Fl_Box text(85, 22, 320, 120, buf);
  text.labelsize(13);
  text.labelfont(FL_HELVETICA);
  text.align(FL_ALIGN_LEFT | FL_ALIGN_TOP | FL_ALIGN_INSIDE);
  Fl_Box llabel(85, 150, 72, 20, "GitHub：");
  llabel.labelsize(13);
  llabel.labelfont(FL_HELVETICA);
  llabel.align(FL_ALIGN_LEFT | FL_ALIGN_CENTER | FL_ALIGN_INSIDE);
  LinkBox link(158, 150, 245, 20, "https://github.com/wune5/mdpad");
  link.labelsize(13);
  link.labelcolor(dark_ ? mdpad::ui_colors(true).accent : mdpad::ui_colors(false).accent);
  Fl_Button close(322, 186, 82, 28, "Close");
  close.labelsize(13);
  close.callback([](Fl_Widget *w, void *) { w->window()->hide(); });
  win.end();
  win.resizable(nullptr);
  win.callback([](Fl_Widget *w, void *) { w->hide(); });
  win.set_modal();
  win.show();
  while (win.shown()) Fl::wait();  // 同 fl_message 的模态等待
}

void AppWindow::dev_about() { show_about(); }

void AppWindow::dev_zoom_pick(int pct) { status_->dev_trigger_zoom(pct); }

void AppWindow::dev_open_link(const std::string &url) { handle_link(url); }

// ---------------------------------------------------------------- 文件关联菜单

void AppWindow::show_assoc_result(bool ok, bool remove, bool ctx) {
  char msg[512];
  if (!ok) {
    std::snprintf(msg, sizeof msg, "%s失败：注册表写入被拒绝。",
                  remove ? "撤销注册" : "注册");
  } else if (ctx) {
    std::snprintf(msg, sizeof msg,
                  remove
                      ? "已撤销右键菜单注册，.md 等文件的右键里不再有 mdpad。"
                      : "已注册右键菜单：.md / .markdown / .mdown / .mkd / .mkdn\n"
                        "右键第一层有「用 mdpad 编辑」（Win11 在「显示更多选项」里）。\n"
                        "撤销：再点一次本菜单项。");
  } else if (remove) {
    std::snprintf(msg, sizeof msg, "已撤销默认打开方式注册。\n\n"
                                   "注意：已经建立的默认打开方式（UserChoice）不会被删除，\n"
                                   "如需更换请在资源管理器里重新指定。");
  } else {
    std::snprintf(msg, sizeof msg,
                  "已注册 .md / .markdown / .mdown / .mkd / .mkdn 的打开方式。\n\n"
                  "关闭本提示会打开 Windows 设置的 mdpad 默认应用页——\n"
                  "点「设为默认值」按钮，双击就交给 mdpad 了（一次设齐全部扩展名）。\n"
                  "撤销登记：再点一次本菜单项。");
  }
  if (quiet_) {
    std::fprintf(stderr, "%s\n", msg);
    std::fflush(stderr);
  } else {
    fl_message("%s", msg);
  }
}

void AppWindow::sync_assoc_menu() {
  if (idx_assoc_ >= 0) {
    // 三态，全部实时探测注册表：UserChoice(真正的默认)优先，
    // 其次 ProgId 登记。置灰表示无需操作。
    if (fileassoc::is_default_open()) {
      menu_->replace(idx_assoc_, "已是默认打开方式");
      menu_->mode(idx_assoc_, FL_MENU_INACTIVE);
    } else {
      menu_->replace(idx_assoc_, fileassoc::default_open_registered()
                                      ? "设为默认打开方式…"
                                      : "注册默认打开方式");
      menu_->mode(idx_assoc_, 0);
    }
  }
  if (idx_ctxmenu_ >= 0)
    menu_->replace(idx_ctxmenu_, fileassoc::context_menu_registered() ? "撤销右键菜单"
                                                                      : "注册右键菜单");
}

// 把 Windows 的「你要如何打开这个文件」选择框拉起来。UserChoice 有哈希保护
// 程序写不了，用户必须亲手选一次；这个对话框就是最短路径——选 mdpad、
// 勾「始终」，一步完成，不用去翻设置页。
void AppWindow::launch_default_open_dialog() {
  // 不能在事件处理回调里直接弹：SHOpenWithDialog 是原生模态 COM 对话框，
  // 此时调用栈上还叠着刚关闭的 fl_message（也是模态泵），嵌套重入会崩
  // （用户实测：对话框没弹、软件崩了；同样的调用在独立进程里 hr=0 正常）。
  // 推迟到主循环空闲时执行，FLTK 对 timeout 回调保证栈是干净的。
  Fl::add_timeout(0.1, cb_open_default_dialog, this);
}

void AppWindow::cb_open_default_dialog(void *v) {
  static_cast<AppWindow *>(v)->open_default_settings();
}

void AppWindow::open_default_settings() {
  // 系统对话框路线全部走到头（均已实测）：进程内直调 SHOpenWithDialog
  // 在 FLTK GUI 进程必崩；OpenWith.exe 只有「仅一次」选择器，-override
  // 要 DelegateExecute 委托配合、直接传参不生效；OpenAs_RunDLL 的经典
  // 框在这台 Win11 上没有「始终」复选框（OpenWithSetDefaultOn 键正常）。
  //
  // 改走设置页直达：RegisteredApplications 已登记 Capabilities（名字
  // mdpad），深链直达 mdpad 的默认应用页面——用户点一下「设为默认值」
  // 按钮，Windows 自己把全部扩展名的 UserChoice 一次写齐（Chrome/
  // Notepad++ 同款合法路径），比逐个扩展名选快且必然生效。
  ShellExecuteW(nullptr, L"open",
                L"ms-settings:defaultapps?registeredAppUser=mdpad", nullptr,
                nullptr, SW_SHOWNORMAL);
}

void AppWindow::cb_toggle_default_open(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  const bool registered = fileassoc::default_open_registered();
  if (!registered) {
    // 未登记：写 ProgId/OpenWithProgids/RegisteredApplications（一次动作）
    const bool ok = fileassoc::register_default_assoc();
    self->show_assoc_result(ok, false, false);
    if (!ok) {
      self->sync_assoc_menu();
      return;
    }
  }
  // 已登记未默认（菜单显示「设为默认打开方式…」）：目的就是设默认，
  // 无论哪种状态进来都把系统选择框拉起来，用户点「始终」落 UserChoice
  if (!self->quiet_) self->launch_default_open_dialog();
  self->sync_assoc_menu();
}

void AppWindow::cb_toggle_ctxmenu(Fl_Widget *, void *v) {
  AppWindow *self = static_cast<AppWindow *>(v);
  const bool registered = fileassoc::context_menu_registered();
  const bool ok = registered ? fileassoc::unregister_context_menu()
                             : fileassoc::register_context_menu();
  self->show_assoc_result(ok, registered, true);
  self->sync_assoc_menu();
}

// ---------------------------------------------------------------- 链接点击

// ---------------------------------------------------------------- 右键菜单

/// 右键菜单的动作编号（CtxEntry::action；负数是分隔线/无动作）
enum CtxAction {
  CtxNone = -1,
  CtxOpenLink = 1,
  CtxCopyLink,
  CtxCut,
  CtxCopy,
  CtxPaste,
  CtxSelectAll,
  CtxCopyHtml,
  CtxFind,
  CtxTableRowAbove,
  CtxTableRowBelow,
  CtxTableRowDel,
  CtxTableColLeft,
  CtxTableColRight,
  CtxTableColDel,
};

std::vector<AppWindow::CtxEntry> AppWindow::build_context_entries(bool has_sel,
                                                                  bool on_link,
                                                                  bool in_table) {
  std::vector<CtxEntry> e;
  if (on_link) {
    e.push_back({CtxOpenLink, "打开链接", true, false});
    e.push_back({CtxCopyLink, "复制链接地址", true, false});
  }
  e.push_back({CtxCut, "剪切", has_sel, false});
  e.push_back({CtxCopy, "复制", has_sel, false});
  e.push_back({CtxPaste, "粘贴", true, false});
  e.push_back({CtxSelectAll, "全选", true, !in_table});
  e.push_back({CtxCopyHtml, "复制为 HTML", has_sel, false});
  e.push_back({CtxFind, "查找…", true, in_table});
  if (in_table) {
    e.push_back({CtxTableRowAbove, "上方插入行", true, false});
    e.push_back({CtxTableRowBelow, "下方插入行", true, false});
    e.push_back({CtxTableRowDel, "删除行", true, false});
    e.push_back({CtxTableColLeft, "左侧插入列", true, false});
    e.push_back({CtxTableColRight, "右侧插入列", true, false});
    e.push_back({CtxTableColDel, "删除列", true, false});
  }
  return e;
}

void AppWindow::show_context_menu(const std::string &link) {
  if (!editor_) return;
  pmd::MdView *v = editor_->view();
  // 光标在表格块里（渲染模式）才追加行列操作；源码模式直接改文本用不上
  bool in_table = false;
  if (!v->source_mode()) {
    const pmd::Document &doc = v->document();
    const int blk = doc.block_at_offset(v->caret_offset());
    in_table = blk >= 0 && size_t(blk) < doc.blocks.size() &&
               doc.blocks[size_t(blk)].kind == pmd::BlockKind::Table;
  }
  const std::vector<CtxEntry> ents =
      build_context_entries(v->has_selection(), !link.empty(), in_table);

  // popup 返回前这些都得活着：label 指针指向 labels，items 在栈上
  std::vector<std::string> labels;
  labels.reserve(ents.size());
  std::vector<Fl_Menu_Item> items;
  items.reserve(ents.size() + 1);
  for (const CtxEntry &ce : ents) {
    labels.push_back(ce.label);
    Fl_Menu_Item mi;
    std::memset(&mi, 0, sizeof mi);
    mi.text = labels.back().c_str();
    mi.flags = ce.enabled ? 0 : FL_MENU_INACTIVE;
    if (ce.divider_after) mi.flags |= FL_MENU_DIVIDER;
    mi.user_data_ = reinterpret_cast<void *>(static_cast<intptr_t>(ce.action));
    items.push_back(mi);
  }
  Fl_Menu_Item term;
  std::memset(&term, 0, sizeof term);
  items.push_back(term);

  const Fl_Menu_Item *picked =
      items.data()->popup(Fl::event_x(), Fl::event_y());
  if (!picked) return;  // 点了菜单外面
  switch (int(reinterpret_cast<intptr_t>(picked->user_data_))) {
    case CtxOpenLink: handle_link(link); break;
    case CtxCopyLink:
      Fl::copy(link.c_str(), int(link.size()), 1);
      toast("链接地址已复制");
      break;
    case CtxCut: v->cut_selection(); break;
    case CtxCopy: v->copy_selection(); break;
    case CtxPaste: v->paste_clipboard(); break;
    case CtxSelectAll: v->select_all(); break;
    case CtxCopyHtml: copy_html(); break;
    case CtxFind: show_find(false); break;
    case CtxTableRowAbove: v->table_insert_row(false); break;
    case CtxTableRowBelow: v->table_insert_row(true); break;
    case CtxTableRowDel: v->table_remove_row(); break;
    case CtxTableColLeft: v->table_insert_col(false); break;
    case CtxTableColRight: v->table_insert_col(true); break;
    case CtxTableColDel: v->table_remove_col(); break;
    default: break;
  }
}

void AppWindow::handle_link(const std::string &url) {
  if (url.size() > 1 && url[0] == '#') {
    if (goto_anchor(url.substr(1))) return;
    toast("没有找到对应的标题");
    return;
  }
  if (url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0) {
#ifdef _WIN32
    const unsigned n = fl_utf8toUtf16(url.c_str(), unsigned(url.size()), nullptr, 0);
    std::vector<unsigned short> w(n ? n : 1);
    fl_utf8toUtf16(url.c_str(), unsigned(url.size()), w.data(), n ? n : 1);
    // shell 里要的是 UTF-16 结尾的 wchar_t 串
    std::vector<wchar_t> wstr(n + 1, L'\0');
    for (unsigned i = 0; i < n; ++i) wstr[i] = wchar_t(w[i]);
    ShellExecuteW(nullptr, L"open", wstr.data(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    toast("暂不支持在当前平台打开网页");
#endif
    return;
  }
  toast("暂不支持打开这个链接");
}

bool AppWindow::goto_anchor(const std::string &anchor) {
  if (!editor_) return false;
  const pmd::Document &doc = editor_->view()->document();
  const bool source = editor_->view()->source_mode();
  std::map<std::string, int> seen;
  for (size_t i = 0; i < doc.blocks.size(); ++i) {
    const pmd::Block &b = doc.blocks[i];
    std::string text = pmd::block_plain_text(b);
    // 渲染模式只认标题块；源码模式里标题是带 # 前缀的普通行，只认带 # 的行
    if (source) {
      if (text.empty() || text[0] != '#') continue;
      const size_t q = text.find_first_not_of('#');
      const size_t s = text.find_first_not_of(' ', q);
      if (s == std::string::npos) continue;
      text = text.substr(s);
    } else {
      if (b.kind != pmd::BlockKind::Heading) continue;
    }
    const std::string slug = github_slug(text);
    // GitHub 规则：同 slug 的第 N 个标题补 -N
    const int dup = seen[slug]++;
    const std::string full = dup == 0 ? slug : slug + "-" + std::to_string(dup);
    if (full == anchor) {
      goto_block(int(i));
      return true;
    }
  }
  return false;
}

void AppWindow::dev_select(int b1, int c1, int b2, int c2) {
  if (!editor_) return;
  pmd::MdView *v = editor_->view();
  const pmd::Document &doc = v->document();
  for (int i = 0; i < int(doc.blocks.size()) && i < 8; ++i) {
    const std::string pt = pmd::block_plain_text(doc.blocks[size_t(i)]);
    std::fprintf(stderr, "[sel] block %d kind=%d chars=%d text=[%.40s]\n", i,
                 int(doc.blocks[size_t(i)].kind), doc.block_char_count(i), pt.c_str());
  }
  v->set_selection(pmd::MdPos(b1, c1), pmd::MdPos(b2, c2));
  redraw();
}

void AppWindow::cb_about(Fl_Widget *, void *v) {
  if (v) static_cast<AppWindow *>(v)->show_about();
}

void AppWindow::cb_close(Fl_Widget *, void *v) { static_cast<AppWindow *>(v)->quit(); }
