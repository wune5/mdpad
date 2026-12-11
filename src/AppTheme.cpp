#include "AppTheme.h"

#include <FL/Fl.H>

#include <algorithm>

#include "pmd/MdLayout.h"

namespace mdpad {

Fl_Color fl_rgb(unsigned rgb) {
  return fl_rgb_color(static_cast<uchar>((rgb >> 16) & 0xFF), static_cast<uchar>((rgb >> 8) & 0xFF),
                      static_cast<uchar>(rgb & 0xFF));
}

void register_fonts() {
  // 覆盖 FLTK 的内置字体索引，等于给「所有控件」换默认字族。
  // 系统里没有就静默保持原样，不会崩，只是字难看一点。
  Fl::set_font(FL_HELVETICA, "Microsoft YaHei UI");
  Fl::set_font(FL_HELVETICA_BOLD, "Microsoft YaHei UI Bold");
  Fl::set_font(FL_HELVETICA_ITALIC, "Microsoft YaHei UI Italic");
  Fl::set_font(FL_HELVETICA_BOLD_ITALIC, "Microsoft YaHei UI Bold Italic");
  Fl::set_font(FL_COURIER, "Consolas");
  Fl::set_font(FL_COURIER_BOLD, "Consolas Bold");
  Fl::set_font(FL_COURIER_ITALIC, "Consolas Italic");
  Fl::set_font(FL_COURIER_BOLD_ITALIC, "Consolas Bold Italic");
  // emoji 短代码专用字体:正文 YaHei 里没有 emoji 字形(FLTK 不做字体
  // 回退),带 STYLE_EMOJI 的 span 排版/绘制都会换到这个字体。
  // Win10+ 自带;系统没有就保持 HELVETICA 原样,顶多画成方框。
  Fl::set_font(FL_FREE_FONT, "Segoe UI Emoji");
  // 字体换了，旧的 fl_width 结果全部作废
  pmd::clear_measure_cache();
}

pmd::Theme theme_for(bool dark, int size_delta) {
  pmd::Theme t;
  // 档位钳在 10..26pt：再小看不清，再大版心就废了
  const int base = std::max(10, std::min(26, kBaseFontSize + size_delta));
  const float k = float(base) / float(kBaseFontSize);

  t.base_font = FL_HELVETICA;
  t.mono_font = FL_COURIER;
  t.emoji_font = FL_FREE_FONT;
  t.base_size = base;
  // 版心只跟一半：全文放大不是为了把字挤出屏幕
  t.margin = int(34.0f * (0.5f + 0.5f * k) + 0.5f);
  t.block_gap = int(13.0f * k + 0.5f);
  t.rule_gap = int(16.0f * k + 0.5f);  // Typora hr { margin:16px 0 }
  // 标题上方「附加」间距:排版栈里它叠在空行侧外距(block_gap≈13)之后,
  // 合计应 = Typora h1-h6 的 margin-top 1rem(16px)——只比段落外距多 3px。
  // 旧值 26 是行距膨胀时代调的,行高改 CSS 语义后每个标题上方多出 ~24px
  t.heading_gap = int(3.0f * k + 0.5f);
  t.indent_step = int(26.0f * k + 0.5f);
  t.code_padding = int(12.0f * k + 0.5f);
  t.code_padding_v = int(9.0f * k + 0.5f);
  // 对齐 Typora 的行距(CSS 语义):行高 = 行内最大字号 × leading,
  // 与字体内置 metrics 无关。Typora 正文/目录 = 字号 × 1.6,这里同语义同值。
  t.line_leading = 1.6f;
  t.table_pad_v = int(8.0f * k + 0.5f);
  t.table_pad_h = int(10.0f * k + 0.5f);
  // 标题字号比例对齐 Typora（h1 2em / h2 1.5em / h3 1.25em）
  t.heading_scale[1] = 2.0f;
  t.heading_scale[2] = 1.5f;
  t.heading_scale[3] = 1.25f;
  t.heading_scale[4] = 1.1f;
  t.heading_scale[6] = 0.95f;
  t.max_image_height = 480;

  if (dark) {
    t.rgb_bg = 0x1E2227;
    t.rgb_fg = 0xD7DEE8;
    t.rgb_muted = 0x8B95A5;
    t.rgb_link = 0x7AB0FF;
    t.rgb_code_fg = 0xCFD8E3;
    t.rgb_code_bg = 0x2A2F37;
    // 代码着色(Atom One Dark,与亮色 CodeMirror 同构;注释 VSCode 暗色绿)
    t.rgb_code_kw = 0xC678DD;
    t.rgb_code_str = 0xE06C75;
    t.rgb_code_cmt = 0x6A9955;
    t.rgb_code_num = 0xD19A66;
    t.rgb_code_fn = 0x61AFEF;
    t.rgb_code_prop = 0x56B6C2;
    t.rgb_quote_bar = 0x47505C;
    t.rgb_quote_bg = 0x252A31;
    t.rgb_rule = 0x39414B;
    t.rgb_table_border = 0x3E4650;
    t.rgb_table_header_bg = 0x2C323A;
    t.rgb_table_zebra = 0x252B33;  // 暗色斑马纹:比页面底色略亮一档
    t.rgb_selection = 0x35597F;
    t.rgb_mark_bg = 0x5A4A1A;
    t.rgb_find_bg = 0x6B571E;
    t.rgb_find_current = 0x9A6B1F;
  } else {
    t.rgb_bg = 0xFFFFFF;
    t.rgb_fg = 0x24292F;
    t.rgb_muted = 0x6E7781;
    t.rgb_link = 0x0B62C4;
    t.rgb_code_fg = 0x24292F;
    t.rgb_code_bg = 0xF2F3F5;
    // 代码着色(从用户 Typora 截图采样 = CodeMirror 默认主题;
    // 注释用用户指定的 VSCode 绿 #008000)
    t.rgb_code_kw = 0x770088;
    t.rgb_code_str = 0xAA1111;
    t.rgb_code_cmt = 0x008000;
    t.rgb_code_num = 0x986801;
    t.rgb_code_fn = 0x0000F0;
    t.rgb_code_prop = 0x0055AA;
    t.rgb_quote_bar = 0xC9CDD3;
    t.rgb_quote_bg = 0xFBFCFD;
    t.rgb_rule = 0xD8DCE1;
    t.rgb_table_border = 0xC8CCD2;
    t.rgb_table_header_bg = 0xF3F4F6;
    t.rgb_table_zebra = 0xF6F8FA;  // GitHub 同款奇数行浅灰
    t.rgb_selection = 0xB6D7FD;
    t.rgb_mark_bg = 0xFFF3B0;
    t.rgb_find_bg = 0xFFE9A8;
    t.rgb_find_current = 0xFFA726;
  }
  return t;
}

void apply_fltk_colors(bool dark) {
  if (dark) {
    Fl::background(38, 41, 46);
    Fl::background2(48, 52, 58);
    Fl::foreground(216, 222, 233);
    Fl::set_color(FL_SELECTION_COLOR, 58, 90, 140);
  } else {
    Fl::background(243, 244, 246);
    Fl::background2(255, 255, 255);
    Fl::foreground(31, 35, 40);
    Fl::set_color(FL_SELECTION_COLOR, 182, 215, 253);
  }
}

UiColors ui_colors(bool dark) {
  UiColors c;
  if (dark) {
    c.window = fl_rgb(0x1E2227);
    c.panel = fl_rgb(0x24282E);
    c.text = fl_rgb(0xD7DEE8);
    c.muted = fl_rgb(0x8B95A5);
    c.line = fl_rgb(0x353B44);
    c.accent = fl_rgb(0x7AB0FF);
  } else {
    c.window = fl_rgb(0xFFFFFF);
    c.panel = fl_rgb(0xF6F7F9);
    c.text = fl_rgb(0x24292F);
    c.muted = fl_rgb(0x6E7781);
    c.line = fl_rgb(0xE3E6EA);
    c.accent = fl_rgb(0x0B62C4);
  }
  return c;
}

}  // namespace mdpad
