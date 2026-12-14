#include "EditorPane.h"

#include <FL/Fl.H>
#include <FL/fl_utf8.h>

#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "AppTheme.h"
#include "DocFile.h"
#include "pmd/MdView.h"

namespace {

bool ends_with(const std::string &s, const char *tail) {
  const size_t n = std::strlen(tail);
  return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}

bool looks_markdown(const std::string &p) {
  std::string lower = p;
  for (char &c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
  static const char *exts[] = {".md", ".markdown", ".mdown", ".mkd", ".mkdn", ".txt"};
  for (const char *e : exts)
    if (ends_with(lower, e)) return true;
  return false;
}

bool readable(const std::string &p) {
  FILE *f = fl_fopen(p.c_str(), "rb");
  if (!f) return false;
  std::fclose(f);
  return true;
}

/// 单行拖放路径的规整：file:// URI 去前缀，%20 这类转义还原。
/// 路径里的中文由 FLTK 直接给 UTF-8，不需要额外解码。
std::string decode_drop_line(const std::string &s) {
  if (s.empty()) return std::string();
  std::string t = s;
  if (t.rfind("file://", 0) == 0) {
    t.erase(0, 7);
    if (!t.empty() && t[0] == '/') t.erase(0, 1);
  }
  std::string out;
  out.reserve(t.size());
  for (size_t i = 0; i < t.size(); ++i) {
    if (t[i] == '%' && i + 2 < t.size() && std::isxdigit(static_cast<unsigned char>(t[i + 1])) &&
        std::isxdigit(static_cast<unsigned char>(t[i + 2]))) {
      out.push_back(char(std::stoi(t.substr(i + 1, 2), nullptr, 16)));
      i += 2;
    } else {
      out.push_back(t[i]);
    }
  }
  return out;
}

/// 首行解码（拖放文件名都在第一行）。
std::string drop_path(const char *t, int n) {
  if (!t || n <= 0) return std::string();
  std::string s(t, size_t(n));
  const size_t nl = s.find_first_of("\r\n");
  if (nl != std::string::npos) s.resize(nl);
  return decode_drop_line(s);
}

/// MdView + 接管拖放。
/// 控件自己的 FL_PASTE 是「粘贴文本」，拖进来一个文件时会被当成文本插进正文——
/// 所以在这一层先拦下：看起来像文件路径就交给宿主打开，其余原样交回去。
class DropView : public pmd::MdView {
 public:
  DropView(int X, int Y, int W, int H) : pmd::MdView(X, Y, W, H) {}
  std::function<void(const std::string &)> on_file;
  std::function<void(const std::string &)> on_image;

  int handle(int e) override {
    switch (e) {
      case FL_DND_ENTER:
      case FL_DND_DRAG:
      case FL_DND_LEAVE:
      case FL_DND_RELEASE:
        return 1;
      case FL_PASTE: {
        // 先看是不是图片：拖/粘一张图进来应当落盘并插链接，而不是把路径当文本插入
        const std::string img = drop_path(Fl::event_text(), Fl::event_length());
        if (!img.empty() && mdpad_is_image_path(img) && readable(img) && on_image) {
          on_image(img);
          return 1;
        }
        // 再看是不是 Markdown 文件：交给宿主打开（宿主走 open_path，
        // 和菜单「打开」最终是同一个入口）
        const std::string p = mdpad_dropped_path(Fl::event_text(), Fl::event_length());
        if (!p.empty() && on_file) {
          on_file(p);
          return 1;
        }
        break;
      }
      default:
        break;
    }
    return pmd::MdView::handle(e);
  }
};

}  // namespace

std::string mdpad_dropped_path(const char *text, int len) {
  const std::string p = drop_path(text, len);
  if (p.empty() || !looks_markdown(p) || !readable(p)) return std::string();
  return p;
}

bool mdpad_is_image_path(const std::string &path) {
  const size_t cut = path.find_last_of('.');
  if (cut == std::string::npos) return false;
  std::string ext;
  for (size_t i = cut + 1; i < path.size(); ++i)
    ext.push_back(char(std::tolower(static_cast<unsigned char>(path[i]))));
  return ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "gif" || ext == "webp" ||
         ext == "bmp" || ext == "svg";
}

EditorPane::EditorPane(int X, int Y, int W, int H) : Fl_Group(X, Y, W, H) {
  box(FL_FLAT_BOX);
  auto *v = new DropView(X, Y, W, H);
  view_ = v;
  v->editable(true);
  v->on_file = [this](const std::string &p) {
    if (on_drop_file) on_drop_file(p);
  };
  v->on_image = [this](const std::string &p) {
    if (on_drop_image) on_drop_image(p);
  };
  v->on_change = [this] {
    if (loading_) return;
    // 内容与磁盘版本一致（比如撤销回原文）就不算脏
    dirty_ = view_->source() != saved_text_;
    if (on_change) on_change();
  };
  resizable(v);
  end();
}

bool EditorPane::load(const std::string &path, std::string *err, bool keep_view) {
  const mdpad::LoadedDoc d = mdpad::load_doc(path);
  if (!d.ok) {
    if (err) *err = d.error;
    return false;
  }
  // 重新加载场景：记住旧视图状态，load 完按内容是否变化选择恢复方式
  const int old_scroll = keep_view ? view_->scroll_position() : 0;
  const int old_caret = keep_view ? view_->caret_offset() : 0;
  const std::string old_text = keep_view ? saved_text_ : std::string();
  loading_ = true;
  view_->set_markdown(d.text.data(), int(d.text.size()));
  view_->base_dir(mdpad::dir_name(path).c_str());
  view_->set_caret_offset(0);
  view_->scroll_to(0);
  loading_ = false;

  path_ = path;
  codepage_ = d.codepage;
  eol_ = d.eol;
  bom_ = d.bom;
  saved_text_ = d.text;
  dirty_ = false;
  if (keep_view) {
    if (old_text == d.text) {
      // 内容没变：像素级恢复。先落光标再定滚动，最后一次调用说了算
      view_->set_caret_offset(old_caret);
      view_->scroll_to(old_scroll);
    } else {
      // 文件被外部改过：布局变了，按源码偏移锚定光标（set_caret_offset
      // 内部会钳制超界偏移），再让视图跟随到光标处
      view_->set_caret_offset(old_caret);
      view_->scroll_to_caret();
    }
  }
  if (on_change) on_change();
  return true;
}

bool EditorPane::save(std::string *err) {
  if (path_.empty()) {
    if (err) *err = "还没有文件名";
    return false;
  }
  return finish_save(path_, err);
}

bool EditorPane::save_as(const std::string &path, std::string *err) {
  return finish_save(path, err);
}

bool EditorPane::finish_save(const std::string &path, std::string *err) {
  if (!mdpad::save_doc(path, view_->source(), bom_, codepage_, eol_, err)) return false;
  path_ = path;
  view_->base_dir(mdpad::dir_name(path).c_str());
  saved_text_ = view_->source();
  dirty_ = false;
  if (on_change) on_change();
  return true;
}

void EditorPane::new_document(const char *welcome) {
  loading_ = true;
  view_->set_markdown(welcome ? welcome : "");
  view_->base_dir("");  // 没保存过就没有相对路径基准
  view_->set_caret_offset(0);
  view_->scroll_to(0);
  loading_ = false;

  path_.clear();
  codepage_ = "UTF-8";
  eol_ = "\n";
  bom_ = false;
  saved_text_ = welcome ? welcome : "";
  dirty_ = false;
  if (on_change) on_change();
}

void EditorPane::apply_theme(bool dark, int size_delta) {
  const pmd::Theme t = mdpad::theme_for(dark, size_delta);
  view_->theme(t);
  view_->color(t.rgb_bg);
  redraw();
}

// ------------------------------------------------------------------ 格式命令
//
// 全部走 replace_range：一次改一处源码，控件自己负责重解析、重排、放光标。
// 有选区就作用在选区上，没有就作用在当前行（块级标记）或光标处（插入）。

namespace {

/// 去掉行首的块级标记（标题 / 引用 / 列表），保留缩进。
/// 换行内标记不动——那是行内命令的事。
std::string strip_block_marker(const std::string &line) {
  size_t i = 0;
  while (i < line.size() && line[i] == ' ') ++i;
  const std::string indent = line.substr(0, i);
  const size_t j = i;
  if (j >= line.size()) return line;

  if (line[j] == '#') {
    size_t k = j;
    while (k < line.size() && line[k] == '#') ++k;
    if (k - j <= 6 && k < line.size() && line[k] == ' ') return indent + line.substr(k + 1);
    return line;
  }
  if (line[j] == '>') {
    size_t k = j + 1;
    while (k < line.size() && line[k] == ' ') ++k;
    return indent + line.substr(k);
  }
  if (j + 1 < line.size() && (line[j] == '-' || line[j] == '*' || line[j] == '+') &&
      line[j + 1] == ' ')
    return indent + line.substr(j + 2);
  {
    size_t k = j;
    while (k < line.size() && std::isdigit(static_cast<unsigned char>(line[k]))) ++k;
    if (k > j && k + 1 < line.size() && line[k] == '.' && line[k + 1] == ' ')
      return indent + line.substr(k + 2);
  }
  // 任务列表的 "[ ] "
  if (j + 3 < line.size() && line[j] == '[' && line[j + 2] == ']' && line[j + 3] == ' ')
    return indent + line.substr(j + 4);
  return line;
}

/// 用一对标记包住选区；已经包着就脱掉。没有选区就插入一对标记并把光标放中间。
void wrap_inline(pmd::MdView *v, const char *mo, const char *mc) {
  const size_t ml = std::strlen(mo), mr = std::strlen(mc);
  int a = 0, z = 0;
  if (v->selection_source_range(&a, &z)) {
    const std::string sel = v->source().substr(size_t(a), size_t(z - a));
    const size_t n = sel.size();
    if (n > ml + mr && sel.compare(0, ml, mo) == 0 && sel.compare(n - mr, mr, mc) == 0) {
      const std::string inner = sel.substr(ml, n - ml - mr);
      v->replace_range(a, int(n), inner.c_str(), int(inner.size()));
    } else {
      const std::string out = std::string(mo) + sel + mc;
      v->replace_range(a, int(n), out.c_str(), int(out.size()));
    }
    return;
  }
  v->insert_at_caret(mo, int(ml));
  v->insert_at_caret(mc, int(mr));
  v->set_caret_offset(v->caret_offset() - int(mr));
}

/// 给选中的每一行（没有选区就是当前行）换一个行首标记。prefix 为空 = 去掉标记。
void set_line_prefix(pmd::MdView *v, const char *prefix) {
  const pmd::Document &doc = v->document();
  int b = doc.line_begin_at(v->caret_offset());
  int e = doc.line_end_at(v->caret_offset());
  int a = 0, z = 0;
  if (v->selection_source_range(&a, &z)) {
    b = doc.line_begin_at(a);
    e = doc.line_end_at(z);
  }
  const std::string block = v->source().substr(size_t(b), size_t(e - b));

  std::string out;
  size_t i = 0;
  while (true) {
    const size_t nl = block.find('\n', i);
    const std::string line =
        block.substr(i, nl == std::string::npos ? std::string::npos : nl - i);
    out += prefix;
    out += strip_block_marker(line);
    if (nl == std::string::npos) break;
    out += '\n';
    i = nl + 1;
  }
  v->replace_range(b, e - b, out.c_str(), int(out.size()));
  v->set_caret_offset(b + int(std::strlen(prefix)));
}

void wrap_link(pmd::MdView *v) {
  int a = 0, z = 0;
  if (v->selection_source_range(&a, &z)) {
    const std::string sel = v->source().substr(size_t(a), size_t(z - a));
    const std::string out = "[" + sel + "](url)";
    v->replace_range(a, int(sel.size()), out.c_str(), int(out.size()));
    // 选中 url 三个字符，直接打字就能替换
    const int ua = a + 1 + int(sel.size()) + 2;
    const pmd::Document &doc = v->document();
    int b1 = 0, c1 = 0, b2 = 0, c2 = 0;
    if (doc.offset_to_pos_clamped(ua, &b1, &c1, false) &&
        doc.offset_to_pos_clamped(ua + 3, &b2, &c2, true))
      v->set_selection(pmd::MdPos(b1, c1), pmd::MdPos(b2, c2));
    return;
  }
  v->insert_at_caret("[链接文字](url)");
}

void insert_code_block(pmd::MdView *v) {
  int a = 0, z = 0;
  if (v->selection_source_range(&a, &z)) {
    const std::string sel = v->source().substr(size_t(a), size_t(z - a));
    const std::string out = "```\n" + sel + "\n```";
    v->replace_range(a, int(sel.size()), out.c_str(), int(out.size()));
    return;
  }
  v->insert_at_caret("```\n\n```");
  v->set_caret_offset(v->caret_offset() - 4);  // 光标落到中间那个空行
}

}  // namespace

void EditorPane::apply_format(Fmt f) {
  pmd::MdView *v = view_;
  switch (f) {
    case Fmt::Bold: wrap_inline(v, "**", "**"); break;
    case Fmt::Italic: wrap_inline(v, "*", "*"); break;
    case Fmt::Strike: wrap_inline(v, "~~", "~~"); break;
    case Fmt::InlineCode: wrap_inline(v, "`", "`"); break;
    case Fmt::Link: wrap_link(v); break;
    case Fmt::H1: set_line_prefix(v, "# "); break;
    case Fmt::H2: set_line_prefix(v, "## "); break;
    case Fmt::H3: set_line_prefix(v, "### "); break;
    case Fmt::H4: set_line_prefix(v, "#### "); break;
    case Fmt::H5: set_line_prefix(v, "##### "); break;
    case Fmt::H6: set_line_prefix(v, "###### "); break;
    case Fmt::Plain: set_line_prefix(v, ""); break;
    case Fmt::BulletList: set_line_prefix(v, "- "); break;
    case Fmt::NumberedList: set_line_prefix(v, "1. "); break;
    case Fmt::Quote: set_line_prefix(v, "> "); break;
    case Fmt::CodeBlock: insert_code_block(v); break;
    case Fmt::Table: v->insert_at_caret("\n| 列 1 | 列 2 |\n| --- | --- |\n|  |  |\n"); break;
    case Fmt::Rule: v->insert_at_caret("\n\n---\n\n"); break;
  }
  if (on_change) on_change();
  v->take_focus();
}

void EditorPane::insert_at_caret(const std::string &s) {
  if (!view_ || s.empty()) return;
  view_->insert_at_caret(s.c_str(), int(s.size()));
  if (on_change) on_change();
}
