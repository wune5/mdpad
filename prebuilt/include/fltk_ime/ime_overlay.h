#pragma once
// 拼音（IME 组合串）内联覆盖层的配色。
//
// 覆盖层画在**宿主自己的正文背景**上（终端是主题的 clear，Markdown 视图是它的
// 正文底色），所以不能顺手拿主题里"跟对话框背景配对"的文字色 —— 那是与 dialog_bg
// 成对的：classic 主题 dialog_bg 浅灰、dialog_text=50,50,50，而正文背景是纯黑，
// 照搬就画成黑底近黑字，根本看不见。
//
// 规则：按宿主背景色的感知亮度**反显** —— 暗底给亮块暗字，亮底给暗块亮字，字色
// 一律取宿主背景色本身（经典 reverse video），这样任何主题、任何背景都不会撞色。
//
// 抽成不依赖 FLTK 的纯函数，是为了能脱离界面单测：宿主工程里扫一遍色域断言即可
// （pterm 用 tools/test_ime_color.cpp，不链 FLTK、不需要输入法）。
#include <cstdint>

struct ImeOverlayColors {
    uint8_t bg_r, bg_g, bg_b;   // 覆盖层底块
    uint8_t fg_r, fg_g, fg_b;   // 拼音字色（= 宿主背景色）
};

inline ImeOverlayColors ime_overlay_colors(uint8_t cr, uint8_t cg, uint8_t cb) {
    // ITU-R BT.601 感知亮度权重
    int lum = (int)(0.299f * cr + 0.587f * cg + 0.114f * cb);
    ImeOverlayColors c;
    // 两端不取纯黑/纯白：纯白块在暗底上太跳，25/235 已能拉开 ≥100 的亮度差
    c.bg_r = c.bg_g = c.bg_b = (lum < 128) ? (uint8_t)235 : (uint8_t)25;
    c.fg_r = cr; c.fg_g = cg; c.fg_b = cb;
    return c;
}

/// 感知亮度（0..255），测试里用来断言"块与字拉得开"。
inline int ime_overlay_lum(uint8_t r, uint8_t g, uint8_t b) {
    return (int)(0.299f * r + 0.587f * g + 0.114f * b);
}
