// MdTheme.h - 排版与配色参数
//
// 颜色统一用 0xRRGGBB 存，由 make_palette() 转成 Fl_Color。
// 这样 Theme 可以安全地作为值类型拷贝，也不会在静态初始化阶段触碰 FLTK 的
// 颜色表（那要求 Fl::init() 已经跑过）。

#ifndef PMD_MD_THEME_H
#define PMD_MD_THEME_H

#include <FL/Fl.H>

#include "MdDocument.h"

namespace pmd {

/// 排版参数与配色。整份 Theme 一起换（字号、间距、颜色都在这里）。
struct Theme {
  Fl_Font base_font = FL_HELVETICA;
  Fl_Font mono_font = FL_COURIER;
  Fl_Font emoji_font = FL_HELVETICA;  ///< emoji 字形所在字体（正文里没有 emoji）
  int base_size = 14;

  // 版心与节奏
  int margin = 22;        ///< 内容到控件边缘
  int block_gap = 9;      ///< 块间距
  int heading_gap = 15;   ///< 标题上方额外间距
  int indent_step = 24;   ///< 列表每层缩进
  int code_padding = 10;  ///< 代码块左右内边距
  int code_padding_v = 7; ///< 代码块上下内边距
  int quote_bar = 3;      ///< 引用竖条宽
  int quote_indent = 14;  ///< 引用缩进
  int rule_gap = 16;      ///< 分隔线上下留白(Typora hr margin:16px 0)

  // 表格
  int table_pad_h = 8;
  int table_pad_v = 5;

  // 图片：超宽按版心等比缩放，超高截到 max_image_height（0 表示不限）
  int max_image_height = 420;
  int image_gap = 3;

  // 行高 = 行内最大字号 × line_leading(CSS 语义,与字体内置 metrics 无关)
  float line_leading = 1.6f;

  // 标题字号比例，索引 0 未用
  float heading_scale[7] = {1.0f, 1.72f, 1.42f, 1.20f, 1.06f, 1.00f, 0.94f};

  // 配色（0xRRGGBB）
  unsigned rgb_bg = 0xFFFFFF;
  unsigned rgb_fg = 0x1F2328;
  unsigned rgb_muted = 0x6E7781;
  unsigned rgb_link = 0x0B62C4;
  unsigned rgb_code_fg = 0x24292F;
  unsigned rgb_code_bg = 0xF2F3F5;
  unsigned rgb_code_kw = 0x770088;   ///< 代码着色:关键字(CodeMirror 默认主题)
  unsigned rgb_code_str = 0xAA1111;  ///< 代码着色:字符串
  unsigned rgb_code_cmt = 0xAA5500;  ///< 代码着色:注释
  unsigned rgb_code_num = 0x116644;  ///< 代码着色:数字
  unsigned rgb_code_fn = 0x0000F0;   ///< 代码着色:函数名(标识符后跟 "(")
  unsigned rgb_code_prop = 0x0055AA; ///< 代码着色:属性("." 之后的标识符)
  unsigned rgb_quote_bar = 0xC9CDD3;
  unsigned rgb_quote_bg = 0xFAFAFA;
  unsigned rgb_rule = 0xD8DCE1;
  unsigned rgb_table_border = 0xC8CCD2;
  unsigned rgb_table_header_bg = 0xF3F4F6;
  unsigned rgb_table_zebra = 0xF6F8FA;  ///< 表格斑马纹(GitHub 同款奇数行)
  unsigned rgb_selection = 0xB6D7FD;
  unsigned rgb_mark_bg = 0xFFF3B0;
  unsigned rgb_find_bg = 0xFFE9A8;      // 查找：所有命中
  unsigned rgb_find_current = 0xFFA726;  // 查找：当前这一个
};

struct FontSpec {
  Fl_Font font;
  int size;
};

/// 解析某个块内某个行内样式最终使用的字体与字号。
FontSpec font_for(const Theme &theme, const Block &block, unsigned style);

/// Theme 转换后的 FLTK 颜色。绘制代码只认这个，不再碰 0xRRGGBB。
struct Palette {
  Fl_Color bg;
  Fl_Color fg;
  Fl_Color muted;
  Fl_Color link;
  Fl_Color code_fg;
  Fl_Color code_bg;
  Fl_Color code_kw;
  Fl_Color code_str;
  Fl_Color code_cmt;
  Fl_Color code_num;
  Fl_Color code_fn;
  Fl_Color code_prop;
  Fl_Color quote_bar;
  Fl_Color quote_bg;
  Fl_Color rule;
  Fl_Color table_border;
  Fl_Color table_header;
  Fl_Color table_zebra;
  Fl_Color selection;
  Fl_Color mark;
  Fl_Color find;
  Fl_Color find_current;
};

Palette make_palette(const Theme &theme);

}  // namespace pmd

#endif  // PMD_MD_THEME_H
