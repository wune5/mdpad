// EditorPane.h - 编辑区外壳
//
// 把 pmd::MdView 包一层，管「这份文档是哪来的、改没改过、存到哪去」。
// 控件自己不知道文件名，也不该知道。

#ifndef MDPAD_EDITOR_PANE_H
#define MDPAD_EDITOR_PANE_H

#include <FL/Fl_Group.H>

#include <functional>
#include <string>

namespace pmd {
class MdView;
}

/// 从拖放/粘贴文本里取出文件路径（UTF-8）。
/// FLTK 把 Explorer 拖放转成一行一个路径的文本；这里取第一行，
/// 支持 file:// URI 和 %20 转义。不像文件、不存在、扩展名不认识
/// 都返回空串——那种情况应当当普通文本粘到正文里。
std::string mdpad_dropped_path(const char *text, int len);

/// 扩展名是不是图片（png/jpg/jpeg/gif/webp/bmp/svg）
bool mdpad_is_image_path(const std::string &path);

/// 工具栏/菜单里的格式动作
enum class Fmt {
  Bold,
  Italic,
  Strike,
  InlineCode,
  Link,
  H1,
  H2,
  H3,
  H4,
  H5,
  H6,
  Plain,  ///< 去掉行首的标题/列表/引用标记
  BulletList,
  NumberedList,
  Quote,
  CodeBlock,
  Table,
  Rule,
};

class EditorPane : public Fl_Group {
 public:
  EditorPane(int X, int Y, int W, int H);

  pmd::MdView *view() const { return view_; }

  /// 加载文件。keep_view 为 true 时（重新加载已打开的文件）保留视图位置：
  /// 内容没变按像素精确恢复滚动和光标；被外部改过则按光标偏移锚定。
  bool load(const std::string &path, std::string *err, bool keep_view = false);
  bool save(std::string *err);
  bool save_as(const std::string &path, std::string *err);
  void new_document(const char *welcome = nullptr);

  bool can_save() const { return !path_.empty(); }
  const std::string &path() const { return path_; }
  const std::string &codepage() const { return codepage_; }
  const std::string &eol() const { return eol_; }
  bool bom() const { return bom_; }

  bool dirty() const { return dirty_; }
  void dirty(bool v) { dirty_ = v; }
  void apply_theme(bool dark, int size_delta = 0);

  /// 套用/取消一个格式。有选区就作用在选区上，否则作用在当前行或光标处。
  void apply_format(Fmt f);

  /// 在光标处插入一段文本（插入图片链接用），光标停在插入内容之后。
  void insert_at_caret(const std::string &s);

  /// 内容或脏状态变了（含保存后清零）
  std::function<void()> on_change;
  /// 有 Markdown 文件被拖进来（宿主直接 open_path，和菜单「打开」同一入口）
  std::function<void(const std::string &)> on_drop_file;
  /// 有图片被拖进来 / 粘进来
  std::function<void(const std::string &)> on_drop_image;

 private:
  bool finish_save(const std::string &path, std::string *err);

  pmd::MdView *view_ = nullptr;
  std::string path_;
  /// 磁盘上的版本（加载/保存时记录）。改动后与它比对：一致就不脏——
  /// 撤销回原文（Ctrl+Z 到底）时脏标记自动消失，关闭也不再问保存。
  std::string saved_text_;
  std::string codepage_ = "UTF-8";
  std::string eol_ = "\n";
  bool bom_ = false;
  bool dirty_ = false;
  bool loading_ = false;
};

#endif  // MDPAD_EDITOR_PANE_H
