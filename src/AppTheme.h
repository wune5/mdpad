// AppTheme.h - 浅色/深色两套配色与字体
//
// 只管「长什么样」，不碰任何控件逻辑。AppWindow 建好控件后调一次 apply_* 就行。

#ifndef MDPAD_APP_THEME_H
#define MDPAD_APP_THEME_H

#include <FL/Fl.H>

#include "pmd/MdTheme.h"

namespace mdpad {

/// 正文默认字号（pt/px）。状态栏百分比、打印字号档位、theme_for 都以它为
/// 100% 基准——改它要同步所有换算点（都引用这个常量，别再写死 15/16）。
inline constexpr int kBaseFontSize = 16;

/// 把 FLTK 的默认字体重定向到中文友好的系统字体（微软雅黑 / Consolas）。
/// 必须在创建任何控件之前调用，之后要 clear_measure_cache() 清掉旧字体度量。
void register_fonts();

/// 编辑器排版参数（字号、行距、版心、配色）。
/// size_delta 是「缩放档位」：0 = 默认 16pt，+1 大一号，-1 小一号。
/// 字号变了，行距、块间距、缩进这些跟着按比例走，只放字号会让版面越来越挤。
pmd::Theme theme_for(bool dark, int size_delta = 0);

/// FLTK 全局配色（对话框、输入框、滚动条都吃这个）。
void apply_fltk_colors(bool dark);

/// 窗口外壳用色：菜单栏、侧栏、状态栏。
struct UiColors {
  Fl_Color window;
  Fl_Color panel;
  Fl_Color text;
  Fl_Color muted;
  Fl_Color line;
  Fl_Color accent;
};
UiColors ui_colors(bool dark);

Fl_Color fl_rgb(unsigned rgb);

}  // namespace mdpad

#endif  // MDPAD_APP_THEME_H
