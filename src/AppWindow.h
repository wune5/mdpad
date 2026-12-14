// AppWindow.h - 主窗口
//
// 五块：菜单栏 / 侧栏 / 编辑区 / 状态栏（工具栏在 P1 加）。
// 只做「宿主该做的事」：文件、最近打开、脏标记、主题、布局。
// 排版和编辑规则全在 pmd::MdView 里，这里不碰。

#ifndef MDPAD_APP_WINDOW_H
#define MDPAD_APP_WINDOW_H

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Preferences.H>

#include <string>
#include <vector>

class Fl_Menu_Bar;
class Fl_Box;
class Fl_Button;
class EditorPane;
class FindBar;
class PreviewWindow;
class Sidebar;
class StatusBar;
class TabBar;

namespace pmd {
class MdView;
}

class AppWindow : public Fl_Double_Window {
 public:
  AppWindow();
  ~AppWindow() override;

  void open_path(const std::string &path);
  void open_startup();
  void set_dark(bool on);
  /// 光标所在块是否显示源码标记（默认开）
  void set_reveal(bool on);
  /// 源码模式：整篇显示 Markdown 原文（可编辑）
  void set_source_mode(bool on);
  /// 打字机滚动（光标钉在视口上方固定的高度）
  void set_typewriter(bool on);
  /// 直接按路径导出 HTML（命令行自检用，不弹对话框）
  bool export_html_to(const std::string &path);
  /// 导出当前文档为 PDF：返回页数；失败返回 -1 并填 *err
  int do_export_pdf(const std::string &path, std::string *err);
  /// 打印当前文档（系统打印对话框）：返回页数；取消返回 0；失败 -1 并填 *err
  int do_print(std::string *err);
  /// 文件菜单：选路径导出 PDF（预览窗口的「导出 PDF…」也走这里）
  bool export_pdf();
  /// 自检：直接导出到 path（不弹框）
  bool dev_export_pdf(const std::string &path);
  /// 把一张图片文件复制到文档旁边的 images/ 并插入链接
  void insert_image_file(const std::string &src);
  /// 字号缩放：档位，0 = 15pt 基准
  void set_zoom(int steps);
  int zoom() const { return zoom_; }
  /// 打印字号（0 = 跟随编辑器；预览窗口的内容缩放写它）
  void set_print_zoom(int pct) { print_zoom_ = pct; }
  int print_zoom() const { return print_zoom_; }
  /// 打印页边距（毫米，{左,右,上,下}）：预览「页面设置」写，导出读
  void set_print_margins(int l, int r, int t, int b) {
    print_mm_[0] = l;
    print_mm_[1] = r;
    print_mm_[2] = t;
    print_mm_[3] = b;
  }
  const int *print_mm() const { return print_mm_; }
  /// 当前编辑视图（预览窗口渲染用；没有编辑器返回 null）
  pmd::MdView *editor_view() const;
  /// 把视图滚到指定块并把光标放过去（大纲点击走这里）
  void goto_block(int block);
  /// 格式命令自检：不依赖鼠标，直接把 apply_format 的几条路径跑一遍
  bool run_format_selftest();
  /// 窗口几何自检（--geom-selftest N）：1=改尺寸+最大化+退出存盘
  /// 2=启动后报告是否按上次状态自动最大化 3=取消最大化+退出存盘
  bool run_geom_selftest(int phase);
  /// 右键上下文菜单自检（--ctx-selftest）：断言各状态下的条目序列与启用位
  bool run_ctx_selftest();
  /// 自检用：在两个标题块之间反复跳转并跟踪滚动，抓「跳转后又被拉回」的漂移
  bool dev_outline_spam(int rounds);
  /// 自检用：SendInput 真实鼠标点击侧栏条目，走完整事件路径，校验每次跳转
  bool dev_click_spam(int rounds);
  /// 自检用：精确复现「光标停在步骤6（标记展开），点步骤4」的跳转序列
  bool dev_outline_repro();

  /// 右键菜单的一个条目。action<0 表示分隔线；enabled=false 显示为灰。
  struct CtxEntry {
    int action;
    std::string label;
    bool enabled;
    bool divider_after;  ///< 本条目后面画分隔线
  };
  /// 按当前状态构造右键菜单条目（show_context_menu 与自检共用）；
  /// in_table = 光标在表格块里，追加行列操作组
  static std::vector<CtxEntry> build_context_entries(bool has_sel, bool on_link,
                                                     bool in_table = false);

  void show_find(bool with_replace);
  void hide_find();
  /// 启动参数/自检用：打开查找条并预填
  void dev_find(const char *q, const char *r);
  /// 启动参数/自检用：等价于点菜单「关于」
  void dev_about();
  /// 自检用：模拟在状态栏缩放下拉里点选一个百分比
  void dev_zoom_pick(int pct);
  /// 自检用：模拟点击正文链接（走 handle_link 完整链路）
  void dev_open_link(const std::string &url);
  /// 自检用：编程设置选区（块下标 + 块内可见字符偏移），复现选区渲染问题
  void dev_select(int b1, int c1, int b2, int c2);
  /// 启动后按上次退出状态恢复最大化（得在 show() 之后调）
  void startup_maximize();
  /// 单实例：接管窗口过程接收第二实例的 WM_COPYDATA（show() 之后调）
  void install_ipc();
  /// 单实例 IPC：把第二实例发来的文件路径调度回事件循环里打开
  /// （public：窗口过程是文件级函数，拿不到 private 成员）
  static void open_from_ipc(void *ud);

  /// 无人值守模式（--snapshot / --selftest）：报错只写 stderr，不弹模态框。
  /// 模态框会把事件循环堵死，脚本里就永远等不到退出。
  void set_quiet(bool on) { quiet_ = on; }

  void resize(int X, int Y, int W, int H) override;
  int handle(int e) override;

 private:
  void build_ui();
  void build_menu();
  void build_toolbar();
  void restyle_toolbar();
  void schedule_menu_rebuild();
  void layout_children();
  void apply_theme();
  // --- 多 tab ---
  /// 新 pane 的公共初始化：挂 on_change/拖放/链接/右键回调，加进窗口
  void setup_pane(EditorPane *p);
  /// 标签标题（文件名；脏标记由 TabBar 按 Item.dirty 另画）
  static std::string tab_title(EditorPane *p);
  /// 用 tabs_ 当前状态刷新 TabBar 显示
  void refresh_tabs();
  /// 切到第 idx 个 tab（隐藏旧 pane、显示新 pane、同步标题/大纲/查找目标）
  void switch_to(int idx);
  /// 关闭第 idx 个 tab（有改动先询问）；最后一个关闭 = 复用为空白文档
  void close_tab(int idx);
  /// tab 右键菜单（刷新 / 打开文件目录 / 复制文件路径 / 关闭）
  void show_tab_menu(int idx);
  /// 从磁盘重读第 idx 个 tab 的文件，丢弃该 tab 未保存的修改（会先确认）
  void reload_tab(int idx);
  /// 找已打开的同路径 tab；没有返回 -1（路径完全一致视为同一文件）
  int tab_of_path(const std::string &path) const;
  /// 可复用的空白 tab（无路径、无改动）；没有返回 -1
  int blank_tab() const;
  /// 针对 pane（而非当前 tab）的保存确认
  bool maybe_save_pane(EditorPane *p);
  /// 当前视图的 HTML 正文（源码模式下按源码重新解析，否则拿不到渲染结果）
  std::string html_body_of(pmd::MdView *v) const;
  /// 报错：正常模式弹框，quiet 模式写 stderr
  void show_error(const std::string &msg);
  /// 点击正文里的链接：#锚点 跳标题，http(s) 开浏览器，其余提示不支持
  void handle_link(const std::string &url);
  /// 在鼠标位置弹右键菜单（MdView::on_context_menu 触发）
  void show_context_menu(const std::string &link);
  /// 按目录锚点跳到对应标题；找不到返回 false
  bool goto_anchor(const std::string &anchor);
  /// 状态栏闪一句提示，3 秒后自动退回常规内容
  void toast(const std::string &msg);
  void show_about();

  /// 重建大纲（渲染模式看块，源码模式扫行首 #）
  void rebuild_outline();
  /// 让大纲高亮跟上「当前所在小节」。滚动时由 on_scroll 实时调用，
  /// 定时器只是兜底，所以这里刻意做得比 update_status 轻。
  void sync_outline_follow();
  void update_title();
  void update_status();
  void autosave_tick();

  void add_recent(const std::string &path);
  void load_prefs();
  void save_prefs();

  void new_doc();
  void open_dialog();
  bool save();
  bool save_as();
  /// 导出为带内嵌 CSS 的单文件 HTML
  bool export_html();
  /// 文件菜单：打开打印预览窗口（懒创建）
  void show_preview();
  /// 把当前文档的 HTML 片段放进剪贴板
  void copy_html();
  /// 把选区按纯文本（不含 Markdown 标记）放进剪贴板
  void copy_plain();
  void pick_recent(int index);
  void quit();

  static void cb_new(Fl_Widget *, void *);
  static void cb_open(Fl_Widget *, void *);
  static void cb_save(Fl_Widget *, void *);
  static void cb_save_as(Fl_Widget *, void *);
  static void cb_close_tab(Fl_Widget *, void *);
  static void cb_export_html(Fl_Widget *, void *);
  static void cb_export_pdf(Fl_Widget *, void *);
  static void cb_preview(Fl_Widget *, void *);
  static void cb_copy_html(Fl_Widget *, void *);
  static void cb_copy_plain(Fl_Widget *, void *);
  static void cb_insert_image(Fl_Widget *, void *);
  static void cb_quit(Fl_Widget *, void *);
  static void cb_recent(Fl_Widget *, void *);
  /// 从磁盘重读当前文件，丢弃未保存的修改（会先确认）
  void reload_file();
  static void cb_reload(Fl_Widget *, void *);
  /// 把 path 复制进剪贴板（tab 右键菜单 / 文件菜单共用）；空路径忽略
  void copy_file_path(EditorPane *p);
  void open_containing_dir(const std::string &path);
  static void cb_open_dir(Fl_Widget *, void *);
  static void cb_copy_path(Fl_Widget *, void *);
  static void cb_undo(Fl_Widget *, void *);
  static void cb_redo(Fl_Widget *, void *);
  static void cb_cut(Fl_Widget *, void *);
  static void cb_copy(Fl_Widget *, void *);
  static void cb_paste(Fl_Widget *, void *);
  static void cb_select_all(Fl_Widget *, void *);
  static void cb_toggle_sidebar(Fl_Widget *, void *);
  /// 菜单/按钮/快捷键共用的翻转入口
  void toggle_sidebar();
  /// 带目标态的版本（状态栏 toggle 按钮点完 value 已是新状态）
  void set_sidebar_visible(bool on);
  /// 大纲栏宽度调整(拖拽右缘手柄;钳制 160..480 且给编辑区留 ≥320)
  void set_sidebar_width(int w);
  int sidebar_width() const { return side_w_; }
  /// 光标是否在大纲栏右缘的拖拽手柄上(右缘 ±3px,纵向在栏内)
  bool over_sidebar_edge(int cx, int cy) const;
  static void cb_status_outline(Fl_Widget *, void *);
  static void cb_status_source(Fl_Widget *, void *);
  static void cb_toggle_reveal(Fl_Widget *, void *);
  static void cb_toggle_source(Fl_Widget *, void *);
  static void cb_toggle_typewriter(Fl_Widget *, void *);
  static void cb_zoom_in(Fl_Widget *, void *);
  static void cb_zoom_out(Fl_Widget *, void *);
  static void cb_zoom_reset(Fl_Widget *, void *);
  /// 状态栏缩放下拉：user_data 是目标百分比
  static void cb_zoom_pct(Fl_Widget *, void *);
  static void cb_toggle_dark(Fl_Widget *, void *);
  void apply_write_em();           ///< 把 write_em_ 落到当前视图并刷新菜单勾选
  static void cb_write_em(Fl_Widget *, void *);  ///< 用户数据 = 档位下标 0..3
  static void cb_fmt(Fl_Widget *, void *);
  static void cb_find_bar(Fl_Widget *, void *);
  static void cb_replace_bar(Fl_Widget *, void *);
  static void cb_autosave(Fl_Widget *, void *);
  static void cb_about(Fl_Widget *, void *);
  static void cb_toggle_default_open(Fl_Widget *, void *);
  static void cb_toggle_ctxmenu(Fl_Widget *, void *);
  static void cb_open_default_dialog(void *);
  /// 打开 Windows 设置里 mdpad 的默认应用页（「设为默认值」一键写齐）
  void open_default_settings();
  /// 文件关联动作的结果提示：正常弹窗说明后续步骤，quiet 模式写 stderr
  void show_assoc_result(bool ok, bool remove, bool ctx);
  /// 文件关联两条菜单项按注册表实际状态显示「注册」或「撤销」
  void sync_assoc_menu();
  /// 拉起 Windows 的「你要如何打开这个文件」选择框（UserChoice 只能用户亲手选）
  void launch_default_open_dialog();
  static void cb_close(Fl_Widget *, void *);
  static void cb_tick(void *);
  static void cb_rebuild_menu(void *);

  static AppWindow *instance_;

  Fl_Menu_Bar *menu_ = nullptr;
  Fl_Box *toolbar_ = nullptr;
  Fl_Box *toolbar_line_ = nullptr;
  std::vector<Fl_Button *> tools_;
  EditorPane *editor_ = nullptr;  ///< 当前 tab 的 pane（切换时更新，别存别处）
  std::vector<EditorPane *> tabs_;  ///< 所有 tab；editor_ == tabs_[cur_]
  int cur_ = 0;
  TabBar *tabbar_ = nullptr;
  Sidebar *side_ = nullptr;
  StatusBar *status_ = nullptr;
  FindBar *find_ = nullptr;
  Fl_Preferences prefs_;

  std::vector<std::string> recent_;
  std::string last_dir_;
  bool dark_ = false;
  bool sidebar_visible_ = true;
  /// 大纲栏宽度(可拖拽,160..480;持久化,拖拽手柄在大纲栏右缘 6px)
  int side_w_ = 212;
  bool side_drag_ = false;  ///< 正在拖拽大纲栏右缘
  int side_drag_dx_ = 0;    ///< 按下点相对手柄中心的偏移(拖拽中保持手感)
  bool autosave_ = true;
  bool reveal_ = true;  ///< 光标所在块显示源码标记
  bool source_ = false;  ///< 源码模式
  /// 上一轮「内容装得下一屏」的判定，给 sync_outline_follow 做迟滞用
  bool fits_prev_ = true;
  bool typewriter_ = false;  ///< 打字机滚动
  int zoom_ = 0;             ///< 字号档位，0 = 15pt
  /// 打印字号：0 = 跟随编辑器档位；否则是百分比（50..200）。
  /// 预览窗口的内容缩放下拉写它，导出读它——预览所见即导出所得。
  int print_zoom_ = 0;
  /// 打印页边距（毫米，{左,右,上,下}），默认各 20mm ≈ 2cm（Preview.h）
  int print_mm_[4] = {20, 20, 20, 20};
  /// 写作宽度（em，0 = 铺满）：编辑视图居中窄版心，打印/导出 PDF 联动同宽
  float write_em_ = 46.0f;
  int idx_write_em_[4] = {-1, -1, -1, -1};  ///< 写作宽度菜单 4 档的 toggle 下标
  PreviewWindow *preview_ = nullptr;  ///< 打印预览窗口（懒创建，dtor 释放）
  double last_change_ = 0.0;  ///< 最后一次改动时刻，自动保存靠它判“停手了”
  bool outline_dirty_ = true;
  bool quiet_ = false;  ///< 见 set_quiet()
  /// 最大化之前的窗口几何（resize() 里持续记录，退出时存它而不是存全屏尺寸）
  int rest_x_ = 0, rest_y_ = 0, rest_w_ = 0, rest_h_ = 0;
  bool start_max_ = false;  ///< 上次退出时是否最大化
  std::string toast_;
  double toast_until_ = 0.0;
  int idx_sidebar_ = -1;
  int idx_dark_ = -1;
  int idx_reveal_ = -1;
  int idx_source_ = -1;
  int idx_typewriter_ = -1;
  int idx_autosave_ = -1;
  int idx_assoc_ = -1;    ///< 帮助/默认打开方式开关菜单项（Win32 才有）
  int idx_ctxmenu_ = -1;  ///< 帮助/右键菜单开关菜单项（Win32 才有）
  int stat_size_ = -1;
  int stat_chars_ = 0;
  int stat_words_ = 0;
  int stat_lines_ = 1;
};

#endif  // MDPAD_APP_WINDOW_H
