// MdLayout.h - 排版结果
//
// 与 Fl_Text_Display 的根本区别：行高是逐行算出来的，所以标题可以真的更大，
// 表格可以有自己的行高。Layout 只依赖 FLTK 的字体度量函数，不碰任何控件。
//
// 一次 build() 产出三层结果：
//   Line      可视行（含若干个 Run），带 y/height/baseline
//   Run       行内一段同字体的文本，指向 Document 里的某个 Span
//   TableGeom 表格的网格线位置
// 控件只负责按这些坐标画，不做任何布局判断。

#ifndef PMD_MD_LAYOUT_H
#define PMD_MD_LAYOUT_H

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "MdDocument.h"
#include "MdPos.h"
#include "MdTheme.h"
#include "MdUtf8.h"

namespace pmd {

/// 指向 Document 内某个 Span 的稳定引用。
/// 不存裸指针：重排会整篇重建 Document，旧指针会悬空。
/// row/col 仅表格单元格使用（普通块为 -1）。
struct SpanRef {
  int block = -1;
  int row = -1;
  int col = -1;
  int span = -1;

  bool operator==(const SpanRef &o) const {
    return block == o.block && row == o.row && col == o.col && span == o.span;
  }
  bool valid() const { return block >= 0 && span >= 0; }
};

/// 按引用取回 Span；越界返回 nullptr（防御：Document 已经被换掉时不会崩）
const Span *resolve_span(const Document &doc, const SpanRef &ref);

/// 一段同字体、同颜色、位置连续的行内文本。
struct Run {
  SpanRef ref;          ///< 文字来源
  unsigned style = 0;   ///< 实际生效的样式（已叠加表格表头等额外修饰）
  int block = -1;
  int off = 0;          ///< 在 span->text 内的起始字节
  int len = 0;          ///< 字节数
  int char_start = 0;   ///< 块内可见字符偏移
  int char_count = 0;
  int x = 0;            ///< 内容坐标（含标记前缀，标记画在 x 起）
  int width = 0;        ///< 含标记前缀的总宽
  int img_h = 0;        ///< STYLE_IMAGE 时的显示高度
  int dy = 0;           ///< 基线偏移:上标负(抬高)、下标正(压低)

  // --- 源码标记前缀（`**` / `# ` / `](url)` 之类）
  /// 只有「正在编辑的那个块」才会带标记：其余块保持 Typora 那种收起来的样子。
  /// 存的是 Document::source 里的字节区间，不额外分配——标记本来就在源码里，
  /// 复制一份纯属浪费。marker_off < 0 表示没有。
  ///
  /// 标记**不占可见字符**（char_count 里没有它），所以加了它之后
  /// 「块内字符偏移」这套坐标完全不变：光标、选区、查找都不用跟着改。
  /// 视觉上它占宽度，文字画在 x + marker_w 处。
  int marker_off = -1;
  int marker_len = 0;
  int marker_w = 0;

  bool has_marker() const { return marker_len > 0; }
};

/// 一个可视行（软换行后的行，不是 Markdown 的逻辑行）。
struct Line {
  int y = 0;        ///< 内容坐标
  int height = 0;
  int baseline = 0;
  int block = -1;
  int char_start = 0;  ///< 本行首字符在块内的偏移
  int char_count = 0;
  int x = 0;      ///< 行左边界（背景填充用）
  int right = 0;  ///< 行右边界
  bool in_table = false;
  int table = -1;  ///< tables() 下标
  /// 仅目录行：点击跳转的目标标题块下标，-1 表示普通行。
  /// 目录行的 runs 引用的是标题块的 span，光标/选区不要落到这些行上。
  int toc_target = -1;
  std::vector<Run> runs;
};

/// 表格网格。x0/x1/top/bottom 是内容坐标，col_x/row_y 是网格线位置。
struct TableGeom {
  int block = -1;
  int x0 = 0, x1 = 0;
  int top = 0, bottom = 0;
  std::vector<int> col_x;  ///< 竖线位置，columns+1 条
  std::vector<int> row_y;  ///< 横线位置，rows+1 条
  int header_rows = 1;
};

/// 图片尺寸查询：由宿主提供（本地文件、内存、网络都在宿主侧解决）。
/// 返回 0x0 表示拿不到图，排版会留一个占位框。
struct ImageSize {
  int w = 0;
  int h = 0;
};
using ImageSizeFn = std::function<ImageSize(const std::string &src)>;

class Layout {
 public:
  void image_size_fn(ImageSizeFn fn) { image_fn_ = std::move(fn); }

  // --- 构建
  /// 按给定宽度重排。doc 必须在本次调用期间有效。
  void build(const Document &doc, const Theme &theme, int width);

  /// 哪个块要显示源码标记（传 -1 表示都不显示）。
  /// 只影响排版：标记会以「弱化文字」的形式插在 span 之间，不占可见字符。
  /// 换块之后要重排受影响的那几个块（见 MdView::sync_reveal）。
  void reveal_block(int block) { reveal_ = block; }
  int reveal_block() const { return reveal_; }

  /// 源码模式：块内文本是原文，行首空白和 Tab 缩进属于内容，不能按 Markdown
  /// 正文那样丢掉。改完要重新 build 才生效。
  void plain(bool on) { plain_ = on; }
  bool plain() const { return plain_; }

  /// 内容带（写作宽度）：排版只占用 [x, x+w) 这段水平区间，Typora 式居中
  /// 由调用方算好 x 传入（一般 = (宽 - w) / 2）。x < 0 或 w <= 0 恢复默认
  /// （占满 margin..width-margin）。改完要重新 build 才生效。
  void content_band(int x, int w) { band_x_ = x; band_w_ = w; }
  /// 版心左缘/宽（无 band 时退回 margin/width-margin），画背景、横线用
  int content_x() const { return band_x_ >= 0 ? band_x_ : theme_.margin; }
  int content_w() const { return band_w_ > 0 ? band_w_ : width_ - 2 * theme_.margin; }

  /// 增量重排：块 [0, first_block) 的行与缓存原样留着，只重排
  /// [first_block, first_suffix)，后面的块整体平移。
  ///
  /// 后缀块的**内容没变**，所以只需要给它们的行加一个 y 位移，不用重新折行、
  /// 也不用重算指纹。这是「编辑大文档不卡」的关键一步：整篇重排在 2 MB 上要 20 ms
  /// 以上，而平移 6 万行只是几次内存搬运。
  ///
  /// first_suffix 是「原来就存在、且内容没变」的第一个块的下标（= first_block +
  /// 新块数）；block_delta 是它相对旧下标平移了多少。三个参数由调用方从增量重解析
  /// 的结果里拿到（IncStats）。分界不合法时自动退回整篇重排。
  void build_from(const Document &doc, const Theme &theme, int width, int first_block,
                  int first_suffix, int block_delta);

  // --- 复用（性能开关）
  /// 块级布局复用：内容/宽度/主题都没变的块直接搬上一轮的行，只重算 y。
  /// 默认开启；关掉只用于对比测试。
  void reuse_layout(bool on) { reuse_ = on; }
  bool reuse_layout() const { return reuse_; }
  /// 上一轮 build 里有多少块走了复用
  int reused_blocks() const { return reused_; }

  // --- 结果
  int height() const { return height_; }
  int width() const { return width_; }
  const Theme &theme() const { return theme_; }
  const std::vector<Line> &lines() const { return lines_; }
  const std::vector<TableGeom> &tables() const { return tables_; }

  // --- 坐标查询
  /// 内容坐标 -> 文档位置。空白区域钳到最近的行。
  bool hit_test(int x, int y, MdPos *pos) const;
  /// 包含该位置的可见行下标；该位置不在任何行上时返回 -1。二分查找。
  /// 连续的空行（代码块里的空行）字符数都是 0，取其中第一行——与 pos_to_xy
  /// 的历史行为一致，改这里会让光标跳行。
  int line_index_of(const MdPos &pos) const;
  /// 文档位置 -> 内容坐标（画光标、滚动到指定位置用）。
  bool pos_to_xy(const MdPos &pos, int *x, int *y, int *line_height) const;
  /// 行内第 ch 个字符（块内字符偏移）的 x（内容坐标），超出则给行尾。
  int x_in_line(const Line &line, int ch) const;
  /// (x, y) 处的链接，没有则返回空串。
  std::string link_at(int x, int y) const;

  /// (x, y) 处目录行的跳转目标（标题块下标）；不是目录行返回 -1。
  int toc_target_at(int x, int y) const;

  /// 与竖直区间 [top, bottom] 相交的行下标范围 [*first, *last)。二分查找，
  /// 用于只画可见区。区间外返回 *first == *last。
  void visible_lines(int top, int bottom, int *first, int *last) const;

  /// 某个块占用的行区间 [*first, *last)。该块没有行时返回 false。
  /// 绘制块级背景时要按整块画（不能从可见区中间开始），用它取边界。
  bool block_lines(int block, int *first, int *last) const;

  /// 内容坐标 y 处（含）往下第一行所属的块下标；文档为空返回 -1。
  /// 大纲跟随滚动用它：把视野顶部换算成块，再对照标题列表就知道读到哪一节了。
  int block_at_content_y(int y) const;

 private:
  /// 一个块上一轮的排版结果，用于块级复用。
  struct BlockCache {
    std::uint64_t fp = 0;
    int first_line = 0;
    int line_count = 0;
    int y_start = 0;
    int y_end = 0;
    bool reusable = false;
    TableGeom geom;  ///< 仅表格块：缓存的网格，复用时只平移 y
  };

  int layout_one(const Block &block, int index, int y);
  int layout_table(const Block &block, int index, int x, int width, int y);
  int layout_toc(const Block &block, int index, int x, int width, int y);
  int wrap_into(const std::vector<Span> &spans, const Block &block, int index,
                int x, int width, int y, int ch_start, int table_index,
                unsigned extra_style, int cell_row, int cell_col,
                std::vector<Line> &out);

  const Document *doc_ = nullptr;
  ImageSizeFn image_fn_;
  Theme theme_;
  int width_ = 0;
  int height_ = 0;

  /// 空块（空行、空列表项）的行高与上升高度。build() 开头算一次：
  /// 这类块没有文字，字体固定是正文字体，每块都去问一遍 fl_height() 纯属浪费
  /// —— 一篇 116 KB 的文档有八九百个空行。
  int blank_line_h_ = 0;
  int blank_asc_ = 0;

  std::vector<Line> lines_;
  std::vector<TableGeom> tables_;
  std::vector<BlockCache> cache_;
  int reveal_ = -1;  ///< 显示源码标记的块，-1 = 无
  bool plain_ = false;  ///< 源码模式：保留行首空白、Tab 按固定宽度
  int band_x_ = -1;  ///< 内容带（写作宽度）左缘，-1 = 未启用
  int band_w_ = 0;   ///< 内容带宽，<= 0 = 未启用
  bool reuse_ = true;
  int reused_ = 0;
};

/// 丢掉文本度量缓存。换了字体/DPI 之后如果发现旧尺寸残留，调用它。
void clear_measure_cache();

}  // namespace pmd

#endif  // PMD_MD_LAYOUT_H
