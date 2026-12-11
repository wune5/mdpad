// Preview.h - 打印预览窗口 + 导出/预览共用的打印版面与分页
//
// 预览不经过 PDF 文件：直接复用 MdView 的打印管线（begin_print →
// print_next_page 分页 → draw_print_page），画出来的就是「将要导出的
// 那一页」，断点逐行一致。显示缩放用离屏超采样位图（打印/离屏表面
// 的 clip 跟随变换矩阵，屏幕不跟随），再缩放画上屏。

#ifndef MDPAD_PREVIEW_H
#define MDPAD_PREVIEW_H

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_RGB_Image.H>

#include <cmath>
#include <memory>
#include <vector>

#include "AppTheme.h"
#include "pmd/MdTheme.h"

class AppWindow;
class Fl_Button;
class Fl_Box;
class Fl_Input_Choice;
class Fl_Group;
class Fl_Scroll;
namespace pmd {
class MdView;
}

namespace mdpad {

// --- A4 打印版面（point = 1/72 英寸）---
//
// Windows 打印驱动的逻辑单位是 point；FLTK 的 printable rect 相对纸张
// 左上角内缩 0.25in（18pt）。版面按**纸张坐标**定义：预览卡片画整张纸，
// 导出时把版心映射进 printable rect（减 18pt）。页边距用户可调（毫米，
// 存 AppWindow，导出与预览共用），plan_print 换算成 pt 填进 PrintLayout。
constexpr int kPaperW = 595;      ///< A4 纸宽
constexpr int kPaperH = 842;      ///< A4 纸高
constexpr int kPaperMargin = 18;  ///< FLTK printable rect 相对纸张的内缩
constexpr int kDefaultMarginMm = 20;  ///< 默认页边距 ≈ 2cm（57pt）
constexpr int kPadPx = 16;        ///< 预览页面卡片与滚动区边缘的留白（像素）

/// 毫米 → point（四舍五入；20mm ≈ 57pt）
inline int mm2pt(int mm) { return int(mm * 72.0 / 25.4 + 0.5); }

/// 打印字号：0 = 跟随编辑器档位；否则是百分比（50..200），映射成基准字号的偏移
inline int content_size_delta(int content_pct, int editor_zoom) {
  if (content_pct <= 0) return editor_zoom;
  const int base = int(std::lround(float(mdpad::kBaseFontSize) * content_pct / 100.0));
  return base - mdpad::kBaseFontSize;
}

/// 一次分页方案。theme/avail_* 与 tops 必须配套使用（同一次 plan_print 产出）。
struct PrintLayout {
  pmd::Theme theme;        ///< 打印主题（固定浅色，不受暗色主题影响）
  int ml = 0, mr = 0, mt = 0, mb = 0;  ///< 版心距纸张四缘（pt）
  int avail_w = 0, avail_h = 0;
  std::vector<int> tops;   ///< tops[i] = 第 i 页页顶（内容 y）；页数 = size()-1
  int pages() const { return int(tops.size()) - 1; }
};

/// 计算分页方案（不画）。margins_mm = {左,右,上,下}（毫米，用户可调）。
/// 内部 begin_print/end_print 包裹，不残留打印状态。
/// 文档为空返回 false（out.tops 仍置成单空白页，页数 1）。
bool plan_print(pmd::MdView *v, int content_pct, int editor_zoom,
                const int margins_mm[4], PrintLayout &out);

/// 把第 page 页（0 基）渲染成位图（2x 超采样，含页码页脚）。
/// 返回的 image 由调用方接管。要求 out 已由 plan_print 填好。
Fl_RGB_Image *render_print_page(pmd::MdView *v, const PrintLayout &out, int page);

}  // namespace mdpad

/// 打印预览窗口：翻页 + 显示缩放（看多大）+ 内容缩放（印出来的字多大）。
class PreviewWindow : public Fl_Double_Window {
 public:
  explicit PreviewWindow(AppWindow *app);
  ~PreviewWindow() override;
  /// 重新规划分页并显示（文档可能已变，每次打开都重算）
  void open();

  int handle(int e) override;

 private:
  /// 页卡片：白底 + 页内容位图 + 边框，尺寸 = 页面 point 尺寸 × 显示缩放
  class PageView : public Fl_Widget {
   public:
    PageView() : Fl_Widget(0, 0, 100, 100) {}
    ~PageView() override;
    void draw() override;
    std::unique_ptr<Fl_RGB_Image> img_;  ///< 当前页位图（2x 超采样）
  };

  void rebuild();         ///< 内容缩放变化后：重算 plan，停在原页
  void goto_page(int p);  ///< 渲染指定页 + 更新工具栏
  void relayout();        ///< 按 disp_pct_ 算 PageView 尺寸（适应页宽实时算）
  void position_right_buttons();  ///< 导出/关闭按钮贴右缘（resize 时跟着走）
  void resize(int X, int Y, int W, int H) override;
  static void cb_prev(Fl_Widget *, void *);
  static void cb_next(Fl_Widget *, void *);
  static void cb_disp(Fl_Widget *, void *);
  static void cb_content(Fl_Widget *, void *);
  static void cb_pagesetup(Fl_Widget *, void *);
  static void cb_print(Fl_Widget *, void *);
  static void cb_export(Fl_Widget *, void *);
  static void cb_close(Fl_Widget *, void *);

  AppWindow *app_;
  Fl_Group *toolbar_ = nullptr;
  Fl_Button *prev_btn_ = nullptr, *next_btn_ = nullptr;
  Fl_Button *print_btn_ = nullptr;
  Fl_Button *export_btn_ = nullptr, *close_btn_ = nullptr, *setup_btn_ = nullptr;
  Fl_Box *page_lab_ = nullptr;
  Fl_Box *disp_lab_ = nullptr, *content_lab_ = nullptr;
  Fl_Input_Choice *disp_choice_ = nullptr;
  Fl_Input_Choice *content_choice_ = nullptr;
  Fl_Scroll *scroll_ = nullptr;
  Fl_Group *content_ = nullptr;  ///< 滚动内容组（(0,0) 起，Fl_Scroll 的约定）
  PageView *page_ = nullptr;
  mdpad::PrintLayout plan_;
  int page_no_ = 0;
  int disp_pct_ = 100;      ///< 默认 100%；0 = 适应页宽
  int disp_resolved_ = 100; ///< 适应页宽算出来的实际百分比（展示用）
};

#endif  // MDPAD_PREVIEW_H
