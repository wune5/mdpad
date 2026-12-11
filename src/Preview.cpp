// Preview.cpp - 打印预览窗口实现
//
// 渲染链路：plan_print（重排 + 分页）→ render_print_page（离屏 2x 超采样
// 画出当前页）→ PageView 把位图缩放画上屏。MdView 的 begin/end_print 在
// 渲染瞬间完成，不把打印状态留在编辑器里。

#include "Preview.h"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Input.H>
#include <FL/Fl_Input_Choice.H>
#include <FL/Fl_Int_Input.H>
#include <FL/Fl_Image_Surface.H>
#include <FL/Fl_Scroll.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

#include "AppTheme.h"
#include "AppWindow.h"
#include "pmd/MdView.h"

namespace {

/// 解析下拉文本：「适应页宽」/「跟随编辑器」→ special_val；
/// 「85%」/「85」→ 钳到 50..200；非法 → fallback
int parse_pct_text(const char *text, const char *special, int special_val, int fallback) {
  if (!text || !*text) return fallback;
  if (std::strncmp(text, special, std::strlen(special)) == 0) return special_val;
  int v = 0;
  if (std::sscanf(text, "%d", &v) != 1) return fallback;
  return std::max(50, std::min(200, v));
}

/// 页边距设置对话框：左/右/上/下（毫米），确定才生效并重排预览
class MarginDialog : public Fl_Double_Window {
 public:
  int mm[4] = {0, 0, 0, 0};
  bool accepted = false;
  MarginDialog(int l, int r, int t, int b) : Fl_Double_Window(290, 180, "页面设置") {
    static const char *names[4] = {"左:", "右:", "上:", "下:"};
    const int vals[4] = {l, r, t, b};
    begin();
    for (int i = 0; i < 4; ++i) {
      auto *lab = new Fl_Box(14, 16 + i * 30, 30, 24, names[i]);
      lab->box(FL_FLAT_BOX);
      lab->align(FL_ALIGN_RIGHT | FL_ALIGN_INSIDE);
      in_[i] = new Fl_Int_Input(50, 16 + i * 30, 70, 24);
      char buf[16];
      std::snprintf(buf, sizeof buf, "%d", vals[i]);
      in_[i]->value(buf);
    }
    auto *hint = new Fl_Box(136, 16, 140, 110,
                            "0–60 毫米\n\n纸张四缘到正文\n的距离，预览和\n导出共用");
    hint->box(FL_FLAT_BOX);
    hint->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE | FL_ALIGN_TOP);
    auto *ok = new Fl_Button(104, 140, 84, 26, "确定");
    auto *cancel = new Fl_Button(196, 140, 84, 26, "取消");
    ok->callback(cb_ok, this);
    cancel->callback(cb_cancel, this);
    end();
    set_modal();
  }

 private:
  Fl_Int_Input *in_[4];
  static void cb_ok(Fl_Widget *, void *ud) {
    auto *d = static_cast<MarginDialog *>(ud);
    for (int i = 0; i < 4; ++i) {
      const int v = std::atoi(d->in_[i]->value());
      d->mm[i] = std::max(0, std::min(60, v));
    }
    d->accepted = true;
    d->hide();
  }
  static void cb_cancel(Fl_Widget *, void *ud) { static_cast<MarginDialog *>(ud)->hide(); }
};

/// Fl_Scroll::scroll_to 不钳偏移：滚轮滚过头会把子控件推出可达区
/// （实测 y=-64，页面顶缘和顶部留白再也回不来）。这个子类在滚轮后把
/// 偏移钳回子控件包围盒范围内。
class ClampedScroll : public Fl_Scroll {
 public:
  ClampedScroll(int X, int Y, int W, int H) : Fl_Scroll(X, Y, W, H) {}
  int handle(int e) override {
    const int r = Fl_Scroll::handle(e);
    if (e == FL_MOUSEWHEEL) clamp();
    return r;
  }
  void set_trace(const Fl_Widget *page, const Fl_Widget *content) {
    trace_page_ = page;
    trace_content_ = content;
  }
  void draw() override {
    if (trace_page_ && std::getenv("PMD_IME_LOG"))
      std::fprintf(stderr, "[scr] draw content=(%d,%d) page=(%d,%d) off=(%d,%d)\n",
                   trace_content_->x(), trace_content_->y(),
                   trace_page_->x(), trace_page_->y(), xposition(), yposition());
    Fl_Scroll::draw();
  }
  void clamp() {
    // 子控件坐标 = 逻辑位置 - 偏移，逻辑包围盒 = 子控件坐标 + 偏移
    int L = 0, T = 0, R = 0, B = 0;
    for (int i = children(); i--;) {
      Fl_Widget *o = child(i);
      if (o == &hscrollbar || o == &scrollbar) continue;
      L = std::min(L, o->x() + xposition());
      T = std::min(T, o->y() + yposition());
      R = std::max(R, o->x() + o->w() + xposition());
      B = std::max(B, o->y() + o->h() + yposition());
    }
    const int maxx = std::max(0, R - L - w());
    const int maxy = std::max(0, B - T - h());
    const int nx = std::max(0, std::min(maxx, xposition()));
    const int ny = std::max(0, std::min(maxy, yposition()));
    if (nx != xposition() || ny != yposition()) scroll_to(nx, ny);
  }
  const Fl_Widget *trace_page_ = nullptr;
  const Fl_Widget *trace_content_ = nullptr;
};

}  // namespace

namespace mdpad {

bool plan_print(pmd::MdView *v, int content_pct, int editor_zoom,
                const int margins_mm[4], PrintLayout &out) {
  out = PrintLayout();
  out.theme = mdpad::theme_for(false, content_size_delta(content_pct, editor_zoom));
  out.ml = mm2pt(margins_mm[0]);
  out.mr = mm2pt(margins_mm[1]);
  out.mt = mm2pt(margins_mm[2]);
  out.mb = mm2pt(margins_mm[3]);
  out.avail_w = std::max(200, kPaperW - out.ml - out.mr);
  out.avail_h = std::max(100, kPaperH - out.mt - out.mb);

  const int total = v->begin_print(out.avail_w, out.theme);
  if (total <= 0) {
    v->end_print();
    out.tops = {0, 0};  // 空文档：一页空白
    return false;
  }
  for (int y0 = 0; y0 < total;) {
    int nx = v->print_next_page(y0, out.avail_h);
    if (nx < 0) break;                    // 剩下的只是底部留白
    if (nx <= y0) nx = y0 + out.avail_h;  // 单行超页高（巨图）：硬切
    out.tops.push_back(y0);
    y0 = std::min(nx, total);
  }
  out.tops.push_back(total);
  v->end_print();
  return true;
}

Fl_RGB_Image *render_print_page(pmd::MdView *v, const PrintLayout &pl, int page) {
  // 1:1 渲染（纸张 point = 图像像素）。GDI 文本的位置不吃 fl_scale 的矩阵
  // 变换（字号吃、位置不吃），fl_scale(2,2) 的「超采样」从未生效——内容
  // 总是 1:1 画在图像左上 1/2，旧显示路径恰好按 1:1 裁剪显示才显得正常；
  // 显示层改为真正缩放后缺陷暴露（内容缩在左上角）。所以直接 1:1 画，
  // 显示放大由 PageView 的 img->scale() 走 StretchBlt。
  Fl_Image_Surface surf(kPaperW, kPaperH);
  v->begin_print(pl.avail_w, pl.theme);
  Fl_Surface_Device::push_current(&surf);
  fl_color(FL_WHITE);
  fl_rectf(0, 0, kPaperW, kPaperH);

  // GDI 文本只认「原始坐标」，矩阵平移无效——把视图临时挪到版心左上
  // （版心留白 - 主题 margin，文字左缘正好落在纸张左边距处），画完恢复。
  const int sx = v->x(), sy = v->y();
  v->position(pl.ml - pl.theme.margin, pl.mt);

  const int y0 = pl.tops[std::size_t(page)], y1 = pl.tops[std::size_t(page) + 1];
  if (y1 > y0) v->draw_print_page(y0, y1 - y0);

  // 页码（和导出同款式同位置）
  char buf[48];
  std::snprintf(buf, sizeof buf, "- %d / %d -", page + 1, pl.pages());
  fl_font(FL_HELVETICA, 9);
  fl_color(mdpad::fl_rgb(0x8A8F98));
  fl_draw(buf, v->x() + pl.theme.margin, v->y() + pl.avail_h + 14, pl.avail_w, 0,
          FL_ALIGN_CENTER);

  v->position(sx, sy);
  Fl_Surface_Device::pop_current();
  v->end_print();
  Fl_RGB_Image *img = surf.image();
  if (std::getenv("PMD_IME_LOG")) {
    // 导出离屏图像 + 关键坐标，定位「内容缩在左上角」发生在渲染层还是显示层
    std::fprintf(stderr, "[pvr] img=%dx%d pos=(%d,%d)->(%d,%d) restore=(%d,%d) "
                 "margin=%d avail=%dx%d y0=%d y1=%d\n",
                 img->w(), img->h(), sx, sy, v->x(), v->y(),
                 pl.ml - pl.theme.margin, pl.mt, pl.theme.margin,
                 pl.avail_w, pl.avail_h, y0, y1);
    const char *tmp = std::getenv("TEMP");
    if (tmp) {
      const std::string path = std::string(tmp) + "\\pvr_page.bmp";
      FILE *fp = std::fopen(path.c_str(), "wb");
      if (fp) {
        const int w = img->w(), h = img->h(), d = img->d();
        const int stride = (w * 3 + 3) & ~3;
        std::fprintf(fp, "BM");  // 手写 24 位 BMP（top-down 行序，biHeight 负）
        const int datasz = stride * h;
        const int total = 54 + datasz;
        std::fwrite(&total, 4, 1, fp);
        int zero = 0, off = 54, hdr = 40, plane = 1, bits = 24;
        std::fwrite(&zero, 4, 1, fp); std::fwrite(&off, 4, 1, fp);
        std::fwrite(&hdr, 4, 1, fp); std::fwrite(&w, 4, 1, fp);
        const int negh = -h;
        std::fwrite(&negh, 4, 1, fp);
        std::fwrite(&plane, 2, 1, fp); std::fwrite(&bits, 2, 1, fp);
        std::fwrite(&zero, 4, 1, fp); std::fwrite(&datasz, 4, 1, fp);
        std::fwrite(&zero, 4, 1, fp); std::fwrite(&zero, 4, 1, fp);
        std::fwrite(&zero, 4, 1, fp); std::fwrite(&zero, 4, 1, fp);
        std::vector<unsigned char> row(stride, 0);
        const unsigned char *src = img->array;
        const int ld = img->ld() ? img->ld() : w * d;
        for (int r = 0; r < h; ++r) {
          for (int c = 0; c < w; ++c) {
            row[c * 3] = src[r * ld + c * d + 2];      // B
            row[c * 3 + 1] = src[r * ld + c * d + 1];  // G
            row[c * 3 + 2] = src[r * ld + c * d];      // R
          }
          std::fwrite(row.data(), 1, stride, fp);
        }
        std::fclose(fp);
      }
    }
  }
  return img;
}

}  // namespace mdpad

// ---------------------------------------------------------------- 窗口

PreviewWindow::PreviewWindow(AppWindow *app)
    : Fl_Double_Window(940, 720, "打印预览"), app_(app) {
  color(mdpad::fl_rgb(0xE9EBEE));

  toolbar_ = new Fl_Group(0, 0, w(), 38);
  toolbar_->box(FL_FLAT_BOX);
  toolbar_->color(mdpad::fl_rgb(0xF5F6F8));

  prev_btn_ = new Fl_Button(10, 6, 30, 26, "@<");
  prev_btn_->box(FL_THIN_UP_BOX);
  prev_btn_->callback(cb_prev, this);
  prev_btn_->deactivate();

  page_lab_ = new Fl_Box(44, 6, 80, 26, "0 / 0");
  page_lab_->box(FL_FLAT_BOX);
  page_lab_->align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE);

  next_btn_ = new Fl_Button(128, 6, 30, 26, "@>");
  next_btn_->box(FL_THIN_UP_BOX);
  next_btn_->callback(cb_next, this);

  auto *disp_lab = new Fl_Box(172, 6, 66, 26, "显示:");
  disp_lab_ = disp_lab;
  disp_lab->box(FL_FLAT_BOX);
  disp_lab->align(FL_ALIGN_RIGHT | FL_ALIGN_INSIDE);
  disp_choice_ = new Fl_Input_Choice(242, 6, 96, 26);
  // 显示缩放只到 100%：页面位图 1:1 渲染，放大显示是插值、文字发虚，
  // 干脆不提供放大档（要看更大的字用「内容缩放」，那是矢量重排）。
  disp_choice_->add("适应页宽");
  disp_choice_->add("50%");
  disp_choice_->add("75%");
  disp_choice_->add("100%");
  disp_choice_->value("100%");  // 默认 100%
  disp_choice_->callback(cb_disp, this);
  // 同状态栏缩放：回车生效（本体回调管菜单选择，input 回调管敲键盘）
  disp_choice_->input()->callback(cb_disp, this);
  disp_choice_->input()->when(FL_WHEN_ENTER_KEY | FL_WHEN_NOT_CHANGED);

  auto *content_lab = new Fl_Box(350, 6, 66, 26, "内容:");
  content_lab_ = content_lab;
  content_lab->box(FL_FLAT_BOX);
  content_lab->align(FL_ALIGN_RIGHT | FL_ALIGN_INSIDE);
  content_choice_ = new Fl_Input_Choice(420, 6, 96, 26);
  content_choice_->add("跟随编辑器");
  content_choice_->add("50%");
  content_choice_->add("80%");
  content_choice_->add("90%");
  content_choice_->add("110%");
  content_choice_->add("120%");
  content_choice_->add("150%");
  content_choice_->value("跟随编辑器");
  content_choice_->callback(cb_content, this);
  content_choice_->input()->callback(cb_content, this);
  content_choice_->input()->when(FL_WHEN_ENTER_KEY | FL_WHEN_NOT_CHANGED);

  setup_btn_ = new Fl_Button(526, 6, 90, 26, "页面设置…");
  setup_btn_->box(FL_THIN_UP_BOX);
  setup_btn_->callback(cb_pagesetup, this);

  print_btn_ = new Fl_Button(0, 6, 70, 26, "打印");  // x 在 position_right_buttons 定
  print_btn_->box(FL_THIN_UP_BOX);
  print_btn_->callback(cb_print, this);

  export_btn_ = new Fl_Button(0, 6, 112, 26, "导出 PDF…");  // x 在 position_right_buttons 定
  export_btn_->box(FL_THIN_UP_BOX);
  export_btn_->callback(cb_export, this);
  close_btn_ = new Fl_Button(0, 6, 70, 26, "关闭");
  close_btn_->box(FL_THIN_UP_BOX);
  close_btn_->callback(cb_close, this);
  toolbar_->end();

  scroll_ = new ClampedScroll(0, 38, w(), h() - 38);
  scroll_->color(mdpad::fl_rgb(0xD8DBDF));
  // 滚动内容组：Fl_Scroll 约定子控件从 (0,0) 摆起（否则 draw 里
  // pos = innerchild - child 会算出负偏移污染 xposition_，页面被推走）。
  // 页面在组内居中 + 四周留白，滚动范围由组尺寸撑出。
  content_ = new Fl_Group(0, 0, 100, 100);
  content_->box(FL_NO_BOX);
  page_ = new PageView();
  content_->end();
  static_cast<ClampedScroll *>(scroll_)->set_trace(page_, content_);
  scroll_->end();

  resizable(scroll_);
  end();
  position_right_buttons();
}

PreviewWindow::~PreviewWindow() = default;

/// 窗口变宽/变窄时工具栏整体归位。Fl_Group 在窗口 resize 时会按比例拉伸
/// 子控件的位置和尺寸,100px 的按钮会被拉宽、固定 x 会被挪走——这里把
/// 全部子控件的几何显式写回,布局完全确定:
///   左侧:翻页/页码/显示/内容 | 526 页面设置…  右缘锚定:打印 | 导出 PDF… | 关闭
void PreviewWindow::position_right_buttons() {
  prev_btn_->resize(10, 6, 30, 26);
  page_lab_->resize(44, 6, 80, 26);
  next_btn_->resize(128, 6, 30, 26);
  disp_lab_->resize(172, 6, 66, 26);
  disp_choice_->resize(242, 6, 96, 26);
  content_lab_->resize(350, 6, 66, 26);
  content_choice_->resize(420, 6, 96, 26);
  setup_btn_->resize(526, 6, 90, 26);

  close_btn_->size(70, 26);
  close_btn_->position(w() - 82, 6);
  export_btn_->size(112, 26);
  export_btn_->position(w() - 202, 6);
  print_btn_->size(70, 26);
  print_btn_->position(w() - 280, 6);
}

void PreviewWindow::resize(int X, int Y, int W, int H) {
  Fl_Double_Window::resize(X, Y, W, H);
  position_right_buttons();
  relayout();  // 适应页宽要重算；固定百分比也要重新居中
}

void PreviewWindow::open() {
  rebuild();
  page_no_ = 0;
  goto_page(0);
  show();
  relayout();  // show 之后才知道真实宽度（适应页宽要用）
  redraw();
}

void PreviewWindow::rebuild() {
  pmd::MdView *v = app_->editor_view();
  const int cur = std::min(page_no_, std::max(0, plan_.pages() - 1));
  mdpad::plan_print(v, app_->print_zoom(), app_->zoom(), app_->print_mm(), plan_);
  page_no_ = std::min(cur, std::max(0, plan_.pages() - 1));
}

void PreviewWindow::relayout() {
  // Fl_Scroll 把滚动偏移烘进子控件坐标（scroll_to 物理挪子控件），先把
  // 偏移归零，子控件坐标才是纯「内容坐标」，下面的摆位才不会叠上旧偏移
  scroll_->scroll_to(0, 0);
  double z;
  if (disp_pct_ <= 0) {
    // 适应页宽：滚动区宽度减去滚动条/边距余量；钳在 100% 以内（放大发虚）
    const int avail = std::max(80, scroll_->w() - 24);
    z = std::min(1.0, double(avail) / double(mdpad::kPaperW));
  } else {
    z = disp_pct_ / 100.0;
  }
  disp_resolved_ = int(z * 100.0 + 0.5);
  // 内容组未滚动时与 scroll 自身位置对齐（Fl_Scroll 的偏移约定：
  // pos = innerchild - child，子控件基准必须等于 scroll 的 x/y，否则
  // draw 里 pos 恒非零，偏移被污染、页面被推走）。尺寸取「页面+四周
  // pad」与可视区的较大者：小于可视区时无滚动条、页面居中且四周有
  // pad；大于时按需出滚动条。内容组会裁掉越界子控件，必须罩住页面。
  const int sx = scroll_->x(), sy = scroll_->y();
  const int pw = std::max(40, int(mdpad::kPaperW * z + 0.5));
  const int ph = std::max(60, int(mdpad::kPaperH * z + 0.5));
  const int cw = std::max(pw + 2 * mdpad::kPadPx, scroll_->w());
  const int ch = std::max(ph + 2 * mdpad::kPadPx, scroll_->h());
  const int px = std::max(mdpad::kPadPx, (scroll_->w() - pw) / 2);
  content_->resize(sx, sy, cw, ch);
  page_->resize(sx + px, sy + mdpad::kPadPx, pw, ph);
  if (std::getenv("PMD_IME_LOG"))
    std::fprintf(stderr, "[pvl] relayout scroll w=%d z=%.2f pw=%d px=%d off=(%d,%d)\n",
                 scroll_->w(), z, pw, px, scroll_->xposition(), scroll_->yposition());
  scroll_->redraw();
}

void PreviewWindow::goto_page(int p) {
  const int npages = std::max(1, plan_.pages());
  page_no_ = std::max(0, std::min(p, npages - 1));

  pmd::MdView *v = app_->editor_view();
  page_->img_.reset(mdpad::render_print_page(v, plan_, page_no_));

  char buf[48];
  std::snprintf(buf, sizeof buf, "%d / %d", page_no_ + 1, npages);
  page_lab_->copy_label(buf);
  if (page_no_ > 0) prev_btn_->activate(); else prev_btn_->deactivate();
  if (page_no_ < npages - 1) next_btn_->activate(); else next_btn_->deactivate();
  // 无条件 relayout：Fl_Scroll 的自动调整可能留下垃圾偏移（实测 -172），
  // relayout 里先归零再显式摆位，页面位置永远由我们决定
  relayout();
  scroll_->scroll_to(0, 0);
  static_cast<ClampedScroll *>(scroll_)->clamp();
  scroll_->redraw();
  page_->redraw();
}

// PageView ----------------------------------------------------------------

PreviewWindow::PageView::~PageView() = default;

void PreviewWindow::PageView::draw() {
  // 白底 + 页内容 + 边框；纸面区分靠 1px 边框，不做阴影
  fl_draw_box(FL_FLAT_BOX, x(), y(), w(), h(), FL_WHITE);
  if (img_) {
    // GDI 的 draw_rgb 只认图像自身的 w_/h_（原始 2x 超采样尺寸），调用方
    // 传入的宽高会被覆盖——必须先 scale() 设定绘制尺寸，位图才跟着显示
    // 缩放走。scale(w,h,0,1) 只改绘制尺寸不动数据， StretchBlt 从原始数据
    // 缩放过来，任意百分比都无损矢量源。
    img_->scale(w(), h(), 0, 1);
    img_->draw(x(), y());
  } else {
    fl_draw_box(FL_FLAT_BOX, x(), y(), w(), h(), mdpad::fl_rgb(0xF0F0F0));
  }
  fl_color(mdpad::fl_rgb(0xB8BCC2));
  fl_rect(x(), y(), w(), h());
}

// 事件 ---------------------------------------------------------------------

int PreviewWindow::handle(int e) {
  switch (e) {
    case FL_KEYDOWN:
    case FL_SHORTCUT: {
      const int key = Fl::event_key();
      if (key == FL_Escape) {
        hide();
        return 1;
      }
      if (key == FL_Left || key == FL_Page_Up) {
        goto_page(page_no_ - 1);
        return 1;
      }
      if (key == FL_Right || key == FL_Page_Down) {
        goto_page(page_no_ + 1);
        return 1;
      }
      break;
    }
    default:
      break;
  }
  return Fl_Double_Window::handle(e);
}

// 回调 ---------------------------------------------------------------------

void PreviewWindow::cb_prev(Fl_Widget *, void *ud) {
  auto *w = static_cast<PreviewWindow *>(ud);
  w->goto_page(w->page_no_ - 1);
}

void PreviewWindow::cb_next(Fl_Widget *, void *ud) {
  auto *w = static_cast<PreviewWindow *>(ud);
  w->goto_page(w->page_no_ + 1);
}

void PreviewWindow::cb_disp(Fl_Widget *, void *ud) {
  auto *w = static_cast<PreviewWindow *>(ud);
  w->disp_pct_ = parse_pct_text(w->disp_choice_->value(), "适应页宽", 0, w->disp_pct_);
  // 显示缩放钳在 100% 以内（1:1 位图，放大即插值发虚）；手输超了回写 100%
  if (w->disp_pct_ > 100) w->disp_pct_ = 100;
  char buf[16];
  std::snprintf(buf, sizeof buf, "%d%%", w->disp_pct_);
  w->disp_choice_->value(buf);
  w->relayout();
  w->goto_page(w->page_no_);
}

void PreviewWindow::cb_content(Fl_Widget *, void *ud) {
  auto *w = static_cast<PreviewWindow *>(ud);
  const int pct = parse_pct_text(w->content_choice_->value(), "跟随编辑器", 0,
                                 w->app_->print_zoom());
  w->app_->set_print_zoom(pct);
  char buf[32];
  if (pct <= 0)
    w->content_choice_->value("跟随编辑器");
  else {
    std::snprintf(buf, sizeof buf, "%d%%", pct);
    w->content_choice_->value(buf);
  }
  const int cur = w->page_no_;
  w->rebuild();
  w->goto_page(cur);
}

void PreviewWindow::cb_pagesetup(Fl_Widget *, void *ud) {
  auto *w = static_cast<PreviewWindow *>(ud);
  const int *mm = w->app_->print_mm();
  MarginDialog d(mm[0], mm[1], mm[2], mm[3]);
  d.show();
  while (d.shown()) Fl::wait();
  if (!d.accepted) return;
  w->app_->set_print_margins(d.mm[0], d.mm[1], d.mm[2], d.mm[3]);
  const int cur = w->page_no_;
  w->rebuild();
  w->goto_page(cur);
}

void PreviewWindow::cb_print(Fl_Widget *, void *ud) {
  std::string err;
  static_cast<PreviewWindow *>(ud)->app_->do_print(&err);  // 提示在 do_print 里
}

void PreviewWindow::cb_export(Fl_Widget *, void *ud) {
  auto *w = static_cast<PreviewWindow *>(ud);
  w->app_->export_pdf();  // do_export_pdf 读 app 的 print_zoom_，和预览所见一致
}

void PreviewWindow::cb_close(Fl_Widget *, void *ud) {
  static_cast<PreviewWindow *>(ud)->hide();
}
