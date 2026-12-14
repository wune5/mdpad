// MdView.h - Markdown 预览控件（带光标，为正编辑做准备）
//
// 自绘控件（Fl_Group + 一个滚动条），不用 Fl_Text_Display：
// 只有自绘才能做到「标题真的更大」和「表格有真网格」。
//
// 分工：
//   MdView    交互与绘制（滚动、选区、光标、复制、点链接）
//   Layout    断行与行高，不碰控件
//   Document  块模型与源码偏移映射
//   MdCaret   光标移动规则（纯函数，可脱离控件测试）
//   MdImageCache  图片加载与缩放缓存（不含网络）
//
// 坐标系有三层，别混：
//   * 内容坐标  (x, y)  相对内容左上角，y 与滚动位置无关，可超出窗口
//   * 控件坐标  内容坐标 + (x(), y() - scroll)
//   * 文档位置  MdPos{block, ch}，ch 是块内可见字符偏移
// 前两层由 Layout 的 hit_test/pos_to_xy 换算，第三层由 Document 换算到源码。

#ifndef PMD_MD_VIEW_H
#define PMD_MD_VIEW_H

#include <FL/Fl_Group.H>

#include <functional>
#include <memory>
#include <string>

#include "MdDocument.h"
#include "MdEditHistory.h"
#include "MdImageCache.h"
#include "MdIncremental.h"
#include "MdLayout.h"
#include "MdPos.h"
#include "MdTheme.h"

class Fl_Scrollbar;

namespace pmd {

/// 输入法提交是一次「全量文本」回调，控件要把它的变化 diff 成一次最小替换。
/// 切点保证落在 UTF-8 字符边界上——否则删一半的汉字会变成乱码。
struct ImeDiff {
  int prefix = 0;       ///< 公共前缀字节数
  int removed = 0;      ///< 旧文本从 prefix 起要删掉的字节数
  std::string inserted; ///< 用来替换的字节
};
ImeDiff ime_diff(const std::string &old_text, const std::string &next_text);

/// 拼音覆盖层（输入法组合串）的配色。
///
/// 底色 = 正文底色往略深/略亮的方向偏一点，字色 = 正文文字色，另加一条下划线。
/// 不用 fltk-ime 的 ime_overlay_colors()：那条是「按宿主底色反显」，给 pterm 那种
/// 深色终端设计的；搬到白纸页面上就变成「一块纯黑底 + 白字」，像排版塌了一块。
/// 文档控件走 Windows 自己的惯例（Word / 记事本 / VS Code 一致）：拼音用正文色写，
/// 底下一层浅色块 + 下划线，表示「这块还没落定」。
/// 通道分开存，不拼成 Fl_Color：FLTK 的 Fl_Color 是 0xRRGGBB00（左移 8 位，
/// 见 fl_rgb_color），自己拼 0xRRGGBB 会被当成索引、红通道直接丢掉——画出来是青色。
/// 绘制时用三参数的 fl_color(r, g, b)，语义没有歧义。
struct ImeOverlayStyle {
  unsigned char bg_r = 255, bg_g = 255, bg_b = 255;  ///< 底块
  unsigned char fg_r = 0, fg_g = 0, fg_b = 0;        ///< 拼音字色
  unsigned char ul_r = 128, ul_g = 128, ul_b = 128;  ///< 下划线
};
/// body_bg / body_fg 都是 0xRRGGBB。
ImeOverlayStyle ime_overlay_style(unsigned body_bg, unsigned body_fg);

class MdView : public Fl_Group {
 public:
  MdView(int X, int Y, int W, int H, const char *L = nullptr);
  ~MdView() override;

  // ------------------------------------------------------------------ 内容
  /// 替换整份 Markdown 并重排。源码会保留在 document().source 里，
  /// 供位置映射与后续编辑使用。
  void set_markdown(const char *utf8, int len = -1);
  /// 读文件并显示。相对图片路径以该文件所在目录为基准。
  /// 路径按 UTF-8 处理（Windows 上走 fl_fopen）。
  void load_file(const char *path);

  /// 解析结果。源码在 document().source。
  const Document &document() const { return doc_; }
  const std::string &source() const { return doc_.source; }

  // ------------------------------------------------------------------ 流式
  // 适合「文本一块一块到达」的场景（模型输出、日志、管道）。
  // 同一轮事件循环里的多次追加会合并成一次重排，最快每 16ms 一次。
  void begin_stream();
  void append_markdown(const char *utf8, int len = -1);
  void end_stream();
  bool streaming() const { return streaming_; }
  /// 是否还有合并中的追加没落到排版上（end_stream 会把它们刷出去）
  bool stream_pending() const { return stream_pending_; }

  /// 追加时是否贴住底部。用户手动往上滚会自动关掉，滚回底部自动打开。
  void stick_to_bottom(bool on);
  bool stick_to_bottom() const { return stick_; }

  // ------------------------------------------------------------------ 坐标与选区
  /// 控件坐标 -> 文档位置。点在空白处会钳到最近的字符。
  bool pos_at(int px, int py, MdPos *pos) const;
  /// 文档位置 -> 内容坐标。*x 为行内偏移，*y 为行顶。
  bool pos_to_xy(const MdPos &pos, int *x, int *y, int *line_height = nullptr) const;
  /// 文档位置 -> 源码字节偏移（编辑用）。-1 表示该处无法映射。
  int offset_at(const MdPos &pos) const { return doc_.pos_to_offset(pos.block, pos.ch); }

  /// 只读的排版结果。给宿主做「排版是否一致」这类检查用（demo 的差分测试就靠它）。
  const Layout &layout() const { return layout_; }

  /// 任务列表方框命中：内容坐标 → (块下标, 源码里 `[` 的偏移)。不在方框上返回 false。
  bool task_box_at(int cx, int cy, int *blk, int *bracket_off) const;
  /// 内容坐标版勾选翻转(自检直接调;FL_PUSH 入口 handle_task_toggle_push 委托它)。
  bool toggle_task_at(int cx, int cy);

  /// 当前选区（锚点到活动端，已排序）。无选区时返回空区间。
  MdRange selection() const;
  bool has_selection() const;
  void set_selection(const MdPos &anchor, const MdPos &active);
  void clear_selection();
  void select_all();
  /// 选区文本：纯文本，不含 Markdown 标记；表格用 \t 分列、\n 分行。
  std::string selection_text() const;
  /// 复制：剪贴板放选区的**源码切片**（含 reveal 态看到的 Markdown 标记，
  /// 和剪切/删除按源码区间操作一致）；端点映射不了时退回纯文本。
  void copy_selection();

  /// 选区对应的源码字节区间 [from, to)。
  /// 和 selection_text() 不同，这里**含**被隐藏的 Markdown 标记——宿主做
  /// 「给选区套 `**`」「剪切」这类源码级操作必须用它。
  /// 没有选区，或端点落在无法映射的位置（表格分隔符、块尾之后）时返回 false。
  bool selection_source_range(int *from, int *to) const { return selection_offsets(from, to); }
  /// 剪切：先把选区按源码切片复制出去（同 copy_selection），再从源码里删掉它。
  void cut_selection();
  /// 把系统剪贴板的内容粘到光标处（和 Ctrl+V 同一条路径，结果走 FL_PASTE）。
  void paste_clipboard() { Fl::paste(*this, 1); }

  // ------------------------------------------------------------------ 查找
  //
  // 在**源码**里找，不是可见文本：搜 `pmd` 能命中 `**pmd**`，搜 `Ctrl+Z` 也能命中
  // 列表里的字面量。命中项转成可见位置后按行高亮，绘制层和选区走同一套换算。
  //
  // 没有搜索框——宿主自己放一个 Fl_Input，把每次变化的文字喂给 find() 就行。
  // 控件的职责只有三件：找出所有命中、画出来、把当前那个滚到可见。

  /// 重新查找。返回命中数；0 表示没有（此时高亮清空）。
  /// from_off < 0 时从光标处开始找第一个；wrap 为 true 时绕回文档开头。
  /// 找到后当前项就是「从 from_off 起的第一个」，并自动滚到可见。
  int find(const char *utf8, bool case_sensitive = false, int from_off = -1, bool wrap = true);
  bool find_next();  ///< 下一个（到底了绕回第一个）
  bool find_prev();
  void clear_find();
  int find_count() const { return int(find_hits_.size()); }
  int find_index() const { return find_current_; }  ///< 从 0 起；-1 表示没有当前项
  /// 当前命中的源码起点；-1 表示没有。
  int find_offset() const;

  // ------------------------------------------------------------------ 光标
  // 光标位置以**可见坐标**为真值（和选区同一套坐标系），源码偏移是派生的
  // caret_offset()，给编辑和输入法用。
  //
  // 控件拿到焦点后才显示光标；没有焦点时 caret() 依然有效，只是不画。
  const MdPos &caret() const { return caret_; }
  /// 光标对应的源码字节偏移。落在不可映射处时取所在块的端点。
  int caret_offset() const { return caret_offset_; }

  /// 把光标放到 pos（会钳到合法范围内）。extend 为 false 时取消选区。
  void set_caret(const MdPos &pos, bool extend = false);
  /// 按源码偏移放光标。偏移落在标记或空行上时退到最近的可显示位置。
  void set_caret_offset(int offset, bool extend = false);

  /// 光标当前是否可见（有焦点、有内容、闪烁相位为「亮」）
  bool caret_visible() const { return caret_on_; }

  // ------------------------------------------------------------------ 源码标记
  /// 是否在「光标所在的那一块」里显示 `**`、`# `、`](url)` 这些源码标记。
  /// 默认开启——这是所见即所得编辑器最要紧的那点手感：不看源码也知道这里是粗体。
  /// 关掉之后所有块都只显示渲染结果，代码里的行为完全不变。
  ///
  /// 实现上标记不占可见字符，只占宽度：所以开关它不会让光标位置、选区、查找结果
  /// 发生任何偏移，最多是那一行重新折一次行。
  void reveal_markers(bool on);
  bool reveal_markers() const { return reveal_on_; }
  /// 把光标滚进视口（上下留一行余量）
  void scroll_to_caret();
  /// 把光标那一行钉到视口靠上三分之一（打字机模式用）
  void center_caret();
  /// 跳到某个块（目录点击、大纲跳转用）：光标落到块首并滚进视口（上方留一点余量）
  void jump_to_block(int block);
  /// 插入点屏幕坐标，交给 fl_set_spot() 定位输入法候选窗。
  /// 光标不可见或没有行时返回 false。
  bool insertion_point(int *x, int *y, int *h) const;

  // ------------------------------------------------------------------ 编辑
  // 默认只读。editable(true) 之后按键才会改源码；只读时键盘只管光标与复制。
  //
  // 所有改动源码的路径最后都走 replace_range()：它一次做完「改 source ->
  // 重解析 -> 重排 -> 放光标 -> 锚定滚动」，宿主只需要接 on_change 做自己的事。
  /// 控件是否接上了输入法（没链 fltk-ime 时永远是 false）。
  bool ime_active() const { return ime_ != nullptr; }
  /// 正在组合的拼音（ASCII）；空串表示没在组合。宿主一般不用管，诊断/测试用。
  const char *ime_composition() const;
  /// 上次上报给输入法的文本（自检用：它必须以光标结尾，见 ime_sync 里的说明）。
  const std::string &ime_reported_text() const;
  /// 给自检用：模拟一次输入法提交（不经过 TSF）。宿主不该调它。
  void ime_commit_for_test(const char *utf8, int cursor) { ime_apply_commit(utf8, cursor); }
  /// 给自检/截图用：假装正在组合这段拼音。传空串恢复。宿主不该调它。
  void ime_compose_for_test(const char *composing);

  void editable(bool on);

  /// 写作宽度（Typora 式居中窄版心），单位 em（乘字号得像素）。
  /// 0 = 占满控件宽（默认）。屏幕与打印共用：打印时按打印字号换算，
  /// 在打印版心里居中——导出 PDF/预览的内容宽和编辑视图一致。
  void content_em(float em) { content_em_ = em; relayout(); }
  float content_em() const { return content_em_; }
  bool editable() const { return editable_; }

  /// 改一段源码：从 offset 起删掉 remove_len 字节，插入 insert。
  /// offset 越界会被钳住。remove_len 与 insert 都为空时什么都不做。
  void replace_range(int offset, int remove_len, const char *insert, int insert_len = -1);

  /// 增量重解析开关。默认开；关掉之后每次编辑都整篇重解析（排查问题、对比性能用）。
  void incremental_parse(bool on) { incremental_ = on; }
  bool incremental_parse() const { return incremental_; }
  int incremental_hits() const { return inc_hits_; }
  int incremental_fallbacks() const { return inc_fallbacks_; }
  /// 最近一次没能走增量的原因（给调试用，可能是 nullptr）
  const char *last_incremental_fallback() const { return last_inc_fallback_; }
  /// 在光标处插入（有选区时先删掉选区）
  void insert_at_caret(const char *utf8, int len = -1);
  void delete_backward();  ///< Backspace：删光标前一个字符
  void delete_forward();   ///< Delete：删光标后一个字符

  /// 回车。在列表项行尾会延续列表（有序列表序号 +1、任务列表重来），
  /// 在空列表项上是「跳出列表」——把行首的项目符号删掉，留下空行。
  /// 其它情况就是插一个 '\n'（源码语义，分段仍然靠空行）。
  void insert_newline();
  /// 退格/删除/回车、可打印字符。public：宿主自检/自动化驱动真实按键路径用。
  int handle_edit_key(int key);
  /// 缩进一级（outdent=false）或退一级。光标在行首时改行首缩进（列表嵌套靠它），
  /// 否则只是在光标处插入/删除缩进宽度。一级 = 两个空格。
  void indent(bool outdent = false);

  // ------------------------------------------------------------------ 表格结构
  // 都要求光标在表格块内（可编辑状态），操作成功返回 true。GFM 一条源码行
  // 对应一个表格行：rows[0] = 源码行 0（表头），源码行 1 是分隔线，
  // rows[i]（i>=1）= 源码行 i+1。列操作整块重写源码行（切格 → 改 → 重建），
  // \| 转义和行内代码里的 | 都不算列分隔。
  bool table_insert_row(bool below);  ///< 上/下插行，光标落新行同列格
  bool table_remove_row();            ///< 删当前行；光标在表头时删整表
  bool table_insert_col(bool right);  ///< 左/右插列，光标落新格
  bool table_remove_col();            ///< 删当前列；只剩一列时删整表
  bool table_remove();                ///< 删除整个表格

  // ------------------------------------------------------------------ 表格悬浮按钮
  /// 表格悬浮控件（Typora 风格）：光标在表格内（可编辑、渲染模式）时显示。
  /// 列按钮贴表格上方（上半 + 左插列 / 下半 − 删列），行按钮贴表格左侧
  /// （上半 + 上插行 / 下半 − 删行）；末尾各有一个「追加」整 + 按钮。
  /// 坐标是**内容坐标**（绘制时 + oy，命中时鼠标坐标 + scroll_ 换算）。
  struct TableBtn {
    int x = 0, y = 0, w = 0, h = 0;
    int row = -1, col = -1;   ///< 动作基准格（行按钮 col=0，列按钮 row=0）
    bool is_col = false;
    bool plus_only = false;   ///< 追加按钮：整块都是 +，没有 − 半区
  };
  std::vector<TableBtn> table_buttons() const;
  /// 命中检测：内容坐标 → 按钮下标 + 半区（0=+ 1=−）。不在按钮上返回 -1。
  int table_button_hit(int content_x, int content_y, int *half) const;

  // ------------------------------------------------------------------ 代码悬浮按钮
  /// 鼠标悬停在代码块上时,右上角(语言标签左侧)浮现「格式化」按钮
  /// (重排缩进,详见 MdFormat;仅括号定层级语言显示)。重排该块源码,
  /// 走 replace_range,可撤销。block = 要格式化的块下标。
  void format_code_block(int block);

  bool can_undo() const { return history_.can_undo(); }
  bool can_redo() const { return history_.can_redo(); }
  void undo();
  void redo();

  /// 内容发生变化时回调（撤销/重做也算）。宿主用它把标题栏的 * 号、脏标记刷新。
  std::function<void()> on_change;

  // ------------------------------------------------------------------ 图片
  /// 自定义来源，优先于本地文件。返回的图归宿主所有，控件不 delete。
  using ImageLoader = MdImageCache::Loader;
  void image_loader(ImageLoader loader);
  /// 宿主注入（网络下载完成后）。同样不转移所有权。
  void set_image(const std::string &src, Fl_Image *img);
  /// 丢掉图片缓存重新加载（注入新图之后调用，占位框会变成真图）
  void reload_images();
  /// 加载失败回调。可能在排版过程中同步触发，里面不要直接重排。
  std::function<void(const std::string &src)> on_image_missing;

  /// 相对图片路径的基准目录（load_file 会自动设置）
  void base_dir(const char *dir);
  const std::string &base_dir() const { return images_.base_dir(); }

  // ------------------------------------------------------------------ 外观与布局
  void theme(const Theme &t);
  const Theme &theme() const { return stored_theme_; }

  /// 源码模式：整篇按 Markdown 原文显示，而不是渲染后的样子。
  ///
  /// 实现上不是另画一层文本，而是让解析器把 source 按行切成「一行一个段落块」，
  /// 于是光标、选区、编辑、撤销、查找、输入法全部沿用同一套块坐标——这就是它
  /// 能「看得到标记又能改」的原因。切回来会重新按 Markdown 排版，内容不变。
  void source_mode(bool on);
  bool source_mode() const { return source_mode_; }
  /// 块级布局复用（默认开）。关掉只用于对比测试。
  void reuse_layout(bool on);
  /// 上一次重排有多少块走了复用
  int reused_blocks() const { return layout_.reused_blocks(); }

  // ------------------------------------------------------------------ 滚动
  void scroll_to(int y);
  int scroll_position() const { return scroll_; }
  int content_height() const { return layout_.height(); }

  // ------------------------------------------------------- 导出 PDF / 打印
  /// 按打印文本宽重排全文（浅色 print_theme、不显示源码标记），返回内容总高。
  /// 屏幕端的主题、reveal、滚动位置会暂存，end_print 恢复。
  /// 用法：begin_print → 循环（print_next_page 分页 → draw_print_page）→ end_print。
  /// 期间当前表面应是分页设备（Fl_Printer / Fl_PDF_File_Surface）。
  int begin_print(int text_width, const Theme &print_theme);
  /// 画一页：内容纵向 [y0, y0+page_h)，内容 y0 画在控件 y() 处。
  /// 打印样式：无光标/选区/查找高亮/滚动条/组合拼音。
  void draw_print_page(int y0, int page_h);
  /// 分页辅助：下一页页顶 = 最后一条完整放进 [y0, y0+page_h) 的行的底边；
  /// 单行超页高时硬切到 y0+page_h；y0 之后只剩底部留白时返回 -1（别再出页）。
  int print_next_page(int y0, int page_h) const;
  /// 结束打印：恢复屏幕宽度布局、主题、reveal 与滚动位置。
  void end_print();

  /// 打字机模式：光标那一行始终停在视口靠上三分之一处，写长文时视线不用跟着往下挪。
  /// 关掉就回到「只把光标滚进视口」的老行为。
  void typewriter(bool on) { typewriter_ = on; }
  bool typewriter() const { return typewriter_; }
  /// 视野顶部（含）所在块的下标；空文档返回 -1。
  /// 宿主用它做「大纲跟随滚动」——自己算的话得同时知道内部布局和滚动偏移。
  int top_visible_block() const { return layout_.block_at_content_y(scroll_); }
  /// 光标那一行是否落在当前可视区内。
  /// 宿主判断「光标停着的那个标题算不算当前所在小节」时要用它——滚远了就不算。
  bool caret_in_view() const;

  // ------------------------------------------------------------------ 回调
  /// 点击链接时回调；不设置则什么都不做。
  std::function<void(const std::string &)> on_link;

  /// 滚动位置变了。滚轮、拖滚动条、键盘翻页、程序调 scroll_to 都会触发。
  /// 宿主用它让「当前所在小节」实时跟上——只靠定时器轮询的话，
  /// 拖动滚动条时高亮是每隔 0.3 秒跳一格，看着像在乱蹦。
  std::function<void()> on_scroll;

  /// 右键按下时回调（宿主弹上下文菜单）；参数是点击位置命中的链接 URL（可空）。
  /// 控件已按惯例处理完落点：点在选区内保留选区，选区外光标落位。
  std::function<void(const std::string &)> on_context_menu;

  /// 最近一次重排耗时（毫秒），调试/压测用
  double last_build_ms() const { return last_build_ms_; }
  /// 累计重排次数（看流式合并是否生效）
  int reflow_count() const { return reflow_count_; }

  // ------------------------------------------------------------------ FLTK
  void draw() override;
  int handle(int event) override;
  void resize(int X, int Y, int W, int H) override;

 private:
  // 重新解析 + 重排。所有改动源码的路径最后都汇到这里。
  void reparse_now();
  /// 编辑之后的重解析：先试增量，不行再整篇。和 reparse_now 唯一的区别在这里。
  void reparse_after_edit(const EditPatch &patch);
  ParseOptions parse_options() const;
  void skip_to_line_start();  ///< 光标跳过紧随其后的换行（回车之后用）
  bool caret_in_table() const;
  void relayout();
  void schedule_stream_flush();
  void flush_stream();
  static void stream_timeout_cb(void *v);
  void apply_palette();

  void clamp_scroll();
  int text_w() const;
  int text_h() const;
  void sync_scrollbar();

  // 光标（MdViewCaret.cpp）
  void sync_caret_offset();      ///< caret_ -> caret_offset_
  void restore_caret();          ///< 重排后 caret_offset_ -> caret_（选区会被丢掉）
  void clamp_caret();            ///< 把 caret_ 钳进当前文档
  /// 让「显示源码标记」的那个块跟着光标走。块变了才重排，块没变立即返回。
  void sync_reveal();
  void blink_start();
  void blink_stop();
  static void blink_cb(void *v);
  void update_spot();            ///< 把插入点位置报给输入法
  int caret_content_x() const;
  int caret_content_y() const;

  // 编辑（MdViewEdit.cpp）
  /// 位置 -> 源码偏移。at_block_end 为 true 时块尾取 src_end（含块级标记），
  /// 为 false 时块首取 src_begin。选区端点与 Backspace 都靠这个对齐到整块。
  int offset_of(const MdPos &pos, bool at_block_end) const;
  /// 选区对应的源码区间；没选区或端点无法映射时返回 false。
  bool selection_offsets(int *from, int *to) const;
  /// 重排前后把光标的内容 y 钉住，视野不会因为上方文字增删而跳。
  void anchor_scroll(int old_caret_y);

  // 查找（MdViewFind.cpp）
  void set_find_current(int index, bool scroll);
  void scroll_to_find(int index);

  // 事件处理（MdView.cpp）
  int handle_mouse(int event);  ///< FL_PUSH / FL_DRAG / FL_RELEASE
  int handle_key();             ///< FL_KEYBOARD：光标移动、选区、复制、滚动
  int handle_move_key(int key, bool shift);  ///< 方向键与 Home/End

  // 绘制（MdViewDraw.cpp）。分层顺序见该文件开头。
  void draw_block_backgrounds(int oy);
  void draw_code_background(int block, int oy);
  void draw_quote_background(int block, int oy);
  /// 行内修饰底色（`code` 灰底、==mark== 黄底）。必须画在查找高亮与选区**之下**：
  /// 以前在文字层里铺，会把先画的选区/查找高亮盖掉（选中的 code 还是白底，
  /// 选区断成几截）。
  void draw_span_backgrounds(int oy);
  void draw_table_grids(int oy);
  void draw_table_buttons(int oy);
  bool handle_table_button_push();  ///< FL_PUSH 命中悬浮按钮时执行动作，返回是否吞掉
  /// FL_PUSH 点在任务列表方框上时翻转勾选（replace_range,可撤销），返回是否吞掉。
  bool handle_task_toggle_push();
  int hover_btn_ = -1;   ///< 悬停的按钮下标，-1 无
  int hover_half_ = 0;   ///< 悬停半区：0=+ 1=−

  // 代码块悬浮「格式化」按钮：鼠标悬停在代码块内才出现(右上角、语言标签左侧)
  int hover_code_ = -1;    ///< 鼠标悬停的代码块下标,-1 无
  bool hover_fmt_ = false; ///< 鼠标是否在按钮上(高亮 + 手型光标)
  bool code_fmt_btn_rect(int *bx, int *by, int *bw, int *bh) const;
  void draw_code_fmt_button(int oy);
  bool handle_code_fmt_push();  ///< FL_PUSH 命中按钮时格式化,返回是否吞掉
  void draw_selection_layer(int oy);
  void draw_find_layer(int oy);
  void draw_text_layer(int oy);
  void draw_caret(int oy);
  void draw_code_label(const Line &ln, const Block &b, int oy);
  void draw_list_marker(const Line &ln, const Block &b, int oy);
  void draw_marker(const Line &ln, const Run &r, int oy);
  void draw_run(const Line &ln, const Run &r, int oy, int sy);
  void draw_image_run(const Line &ln, const Run &r, const Span &sp, int oy);
  void draw_text_run(const Line &ln, const Run &r, const Span &sp, int oy, int sy);

  Document doc_;
  Layout layout_;
  Theme theme_;
  /// 调用方设定的主题原文。theme_ 可能是它按源码模式改造后的版本，
  /// 切换模式时要能还原，所以要单独留一份。
  Theme stored_theme_;
  Palette pal_;
  MdImageCache images_;

  // 打印/导出状态（begin_print..end_print 期间有效）
  bool printing_ = false;
  float content_em_ = 0;  ///< 写作宽度（em），0 = 占满控件宽
  int print_y0_ = 0, print_h_ = 0;
  int print_text_w_ = 0;  ///< 打印布局用的文本宽（裁剪不能拿屏幕的 text_w 凑合）
  Theme saved_theme_;
  Palette saved_pal_;
  int saved_scroll_ = 0;
  bool saved_reveal_ = true;
  /// 当前绘制应覆盖的内容纵向范围：平时是可视区，打印时是当前页。
  void current_range(int *first, int *last) const;

  Fl_Scrollbar *vbar_ = nullptr;
  int scroll_ = 0;
  bool dragging_ = false;
  bool drag_moved_ = false;
  /// 这一次「按下→拖动→抬起」落在滚动条上：后续的 DRAG/RELEASE 必须继续发给它，
  /// 否则滑块按得下去但拖不动（Fl_Scrollbar 要靠连续的 FL_DRAG 更新值）。
  bool vbar_drag_ = false;
  std::string hover_link_;

  /// 一个查找命中。只存源码区间，可见位置等真正要画的时候再算——一次搜索可能有
  /// 几万处命中，每处都换算一遍（还要二分找块）纯属浪费，屏幕上一屏也就几十处。
  struct FindHit {
    int off = -1;  ///< 源码起点
    int len = 0;   ///< 源码字节长度
  };
  std::vector<FindHit> find_hits_;
  int find_current_ = -1;

  MdPos sel_a_;    ///< 选区锚点
  MdPos caret_;    ///< 光标 = 选区活动端
  int caret_offset_ = 0;   ///< caret_ 对应的源码偏移（编辑/IME 用）
  int caret_goal_x_ = -1;  ///< 连续上下移动时保持的列位置（内容坐标）
  bool caret_on_ = false;  ///< 有焦点，逻辑上要画光标
  bool caret_lit_ = true;  ///< 闪烁相位：这一拍亮不亮
  bool blink_pending_ = false;

  bool incremental_ = true;
  int inc_hits_ = 0;
  int inc_fallbacks_ = 0;
  const char *last_inc_fallback_ = nullptr;
  IncLimits inc_limits_;

  bool streaming_ = false;
  bool stick_ = true;
  bool stream_pending_ = false;
  int reflow_count_ = 0;
  double last_flush_time_ = 0.0;  ///< 上次重排的时刻（秒，单调时钟）
  double last_build_ms_ = 0.0;

  // ------------------------------------------------------------------ 输入法
  //
  // Windows 下接 fltk-ime（TSF 客户端）。控件自己做的只有三件事：上报插入点矩形、
  // 上报光标附近那几行文本、接住「全量文本」提交回调把它 diff 成一次 replace_range。
  // 库负责 text store、候选框定位、Enter/Esc 残留拼音上屏。
  //
  // 为什么不自绘拼音：中文输入法走 TSF 时不弹浮动组合窗，它把拼音写进应用的
  // text store 指望应用内联显示，所以覆盖层得自己画（ime_draw）。
  //
  // 没有链上 fltk-ime 时这里全是空实现，行为与之前完全一样。
  struct ImeState;
  // 自定义删除器：ImeState 的定义只在 MdViewIme.cpp 里，默认删除器要在头文件
  // 可见处生成 delete，编译不过。
  struct ImeDeleter {
    void operator()(ImeState *p) const;
  };
  std::unique_ptr<ImeState, ImeDeleter> ime_;
  std::string ime_drawn_;  ///< 上次画出来的组合串，变了才 redraw
  std::string ime_preview_;  ///< 假的组合串（截图用），平时是空的
  bool ime_in_commit_ = false;  ///< 正在把提交落进文档，期间不回写 text store
  bool ime_dirty_ = false;      ///< 基线变了，等下一拍再上报给输入法
  double ime_last_edit_ = 0;    ///< 最近一次编辑的时刻（调试用：量「按键到重绘」）

  void ime_init();
  void ime_focus(bool on);                           ///< 取得/交出输入法焦点
  bool ime_composing() const;                        ///< 正在组合拼音
  void ime_sync();                                   ///< 更新基线，标脏等下一拍上报
  void ime_push();                                   ///< 真正调 spot/text（跨进程，不能进按键路径）
  void ime_drop();                                   ///< 文档换了，旧上报作废
  void ime_draw(int oy);                             ///< 组合拼音覆盖层
  void ime_apply_commit(const char *utf8, int cursor);
  static void ime_commit_cb(const char *utf8, int cursor, void *user);
  static void ime_tick(void *v);

  // 编辑
  bool editable_ = false;
  bool reveal_on_ = true;  ///< 光标所在块显示源码标记（见 reveal_markers）
  bool source_mode_ = false;  ///< 源码模式（见 source_mode）
  bool typewriter_ = false;  ///< 打字机模式（见 typewriter）
  EditHistory history_;
  double last_edit_time_ = 0.0;  ///< 上一次编辑的时刻，用于合并撤销记录
  bool merge_barrier_ = true;    ///< 光标动过/刚撤销过，下一次输入另起一条
};

}  // namespace pmd

#endif  // PMD_MD_VIEW_H
