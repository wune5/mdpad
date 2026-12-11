// mdpad - Markdown 查看与编辑工具
//
// 渲染与编辑全部交给 pmd::MdView（fltk-pmd），这里只负责把窗口立起来。

#include <FL/Fl.H>
#include <FL/fl_draw.H>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#endif

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <string>
#include <vector>

#include <FL/fl_utf8.h>
#ifdef _WIN32
#  include <FL/x.H>  // fl_xid()
#endif

#include "AppTheme.h"
#include "AppWindow.h"
#include "FileAssoc.h"

namespace {

AppWindow *g_win = nullptr;
std::string g_path;            ///< 命令行带来的文件
const char *g_snap = nullptr;  ///< --snapshot 输出路径
double g_snap_delay = 0.9;     ///< 等首帧画完再抓
int g_theme = -1;              ///< --dark / --light 强制主题，-1 = 用配置
int g_reveal = -1;             ///< --reveal / --no-reveal 强制源码标记，-1 = 用配置
int g_typewriter = -1;         ///< --typewriter / --no-typewriter，-1 = 用配置
int g_source_mode = -1;        ///< --source / --no-source 强制源码模式，-1 = 用配置
std::string g_export_html;     ///< --export-html 路径：导出后退出（自检用）
std::string g_export_pdf;      ///< --export-pdf 路径：导出后退出（自检用）
int g_zoom = -999;             ///< --zoom N：字号档位，-999 = 用配置
std::string g_insert_image;    ///< --insert-image 路径：打开后插入这张图（自检用）
int g_crop[4] = {0, 0, 0, 0};  ///< --crop x,y,w,h；w/h 为 0 表示不裁
bool g_want_console = false;
bool g_want_help = false;
bool g_want_version = false;
int g_want_register = 0;  ///< 1 = --register，-1 = --unregister，0 = 无
int g_goto_block = -1;  ///< --goto N：打开后跳到第 N 个块（自检用）
int g_outline_spam = 0;  ///< --outline-spam N：反复跳标题抓滚动漂移（自检用）
int g_click_spam = 0;    ///< --click-spam N：SendInput 真实点击侧栏（自检用）
bool g_outline_repro = false;  ///< --outline-repro：步骤6→步骤4 精确复现
bool g_selftest = false;
int g_geom_selftest = 0;          ///< --geom-selftest N：窗口几何自检阶段
bool g_ctx_selftest = false;      ///< --ctx-selftest：右键菜单条目自检
bool g_about = false;             ///< --about：等价于点菜单「关于」（自检用）
int g_zoom_pick = -1;             ///< --zoom-pick N：模拟在状态下拉里选 N%（自检用）
const char *g_anchor = nullptr;   ///< --anchor SLUG：模拟点目录里的 #锚点 链接（自检用）
int g_select[4] = {-1, -1, -1, -1};  ///< --select b1,c1,b2,c2：编程设置选区（自检用）
const char *g_find = nullptr;     ///< --find TEXT：启动就打开查找条
const char *g_replace = nullptr;  ///< --replace TEXT：同时打开替换行

const char *kUsage =
    "mdpad " MDPAD_VERSION " - Markdown editor\n"
    "usage: mdpad [options] [file.md]\n"
    "\n"
    "  --console          show a console window for diagnostics\n"
    "                     (attaches to the parent console when started from one)\n"
    "  --dark / --light   force the color theme for this run\n"
    "  --snapshot FILE    render one frame to FILE (24-bit BMP) and exit\n"
    "  --crop x,y,w,h     crop rectangle used by --snapshot\n"
    "  --delay SEC        wait before --snapshot (default 0.9)\n"
    "  --register         register file types (.md/.markdown/...) for the current\n"
    "                     user: ProgId with proper file icon, appears in Open With\n"
    "  --unregister       remove those registrations\n"
    "  --version          print version and exit\n"
    "  --help             this message\n";

/// 程序是 GUI 子系统的（双击不弹黑框），stdio 本来没有去处。
/// 只有显式要求时才挂控制台，并把代码页切成 UTF-8——我们自己吐的日志就是 UTF-8，
/// 不切的话在中文系统默认的 GBK 控制台里全是乱码。
/// 但如果 stdout 已经有去处（重定向到文件、或从控制台继承的句柄），别动它——
/// 否则 freopen(CONOUT$) 会把重定向抢走。
void attach_console() {
#ifdef _WIN32
  if (GetStdHandle(STD_OUTPUT_HANDLE) != nullptr &&
      GetStdHandle(STD_OUTPUT_HANDLE) != INVALID_HANDLE_VALUE) {
    DWORD mode = 0;
    // 有真实句柄就只切代码页，不重开控制台
    if (GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode)) {
      SetConsoleOutputCP(CP_UTF8);
      SetConsoleCP(CP_UTF8);
    }
    return;
  }
  if (!AttachConsole(ATTACH_PARENT_PROCESS) && !AllocConsole()) return;
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);
  FILE *f = nullptr;
  freopen_s(&f, "CONOUT$", "w", stdout);
  freopen_s(&f, "CONOUT$", "w", stderr);
  freopen_s(&f, "CONIN$", "r", stdin);
  if (stderr) std::setvbuf(stderr, nullptr, _IONBF, 0);
#endif
}

/// GUI 程序也会继承启动它的那个控制台的标准句柄，直接打印就行，不用弹窗。
void show_usage() {
  std::fputs(kUsage, stderr);
  std::fflush(stderr);
}

#ifdef _WIN32

/// 单实例：把文件转发给已在运行的 mdpad（那里开一个新标签），然后让出舞台。
/// 返回 true = 已有实例并且转发成功，调用方应当直接退出。
/// 找主窗口靠枚举：mdpad.exe 的可见顶层窗口、标题以 "mdpad" 开头
/// （排除预览窗口「打印预览」；标题里文件名会变，所以只比对前缀）。
struct FindFirst {
  DWORD self_pid = 0;
  HWND hwnd = nullptr;
  DWORD pid = 0;
};

BOOL CALLBACK find_first_enum(HWND hwnd, LPARAM lp) {
  FindFirst *f = reinterpret_cast<FindFirst *>(lp);
  if (!IsWindowVisible(hwnd)) return TRUE;
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid == f->self_pid || pid == 0) return TRUE;
  WCHAR exe[MAX_PATH] = {};
  DWORD n = MAX_PATH;
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!h) return TRUE;
  const bool ok = QueryFullProcessImageNameW(h, 0, exe, &n) != 0;
  CloseHandle(h);
  if (!ok) return TRUE;
  // 只认 mdpad.exe（大小写不敏感）；路径任意
  const std::wstring image(exe, n);
  const size_t slash = image.find_last_of(L"\\/");
  const std::wstring name = image.substr(slash + 1);
  if (_wcsicmp(name.c_str(), L"mdpad.exe") != 0) return TRUE;
  WCHAR title[64] = {};
  GetWindowTextW(hwnd, title, 64);
  if (wcsncmp(title, L"mdpad", 5) != 0) return TRUE;  // 排除「打印预览」等
  f->hwnd = hwnd;
  f->pid = pid;
  return FALSE;  // 找到了，停
}

bool forward_to_running_instance(const std::string &path_utf8) {
  // 命名互斥量：第一实例持有到退出；ERROR_ALREADY_EXISTS = 已有实例
  HANDLE mu = CreateMutexW(nullptr, TRUE, L"Local\\mdpad.single.instance");
  const bool existing = (mu != nullptr && GetLastError() == ERROR_ALREADY_EXISTS);
  if (mu && !existing) return false;  // 我们是第一实例：持有锁，继续正常启动
  if (mu) CloseHandle(mu);

  FindFirst f;
  f.self_pid = GetCurrentProcessId();
  EnumWindows(find_first_enum, reinterpret_cast<LPARAM>(&f));
  if (!f.hwnd) return false;  // 找不到窗口（可能正在退出）：自己启动，别丢请求

  // 先声明我们要让第一实例到前台，否则 Windows 的前台锁定策略会拒绝
  AllowSetForegroundWindow(f.pid);

  COPYDATASTRUCT cds;
  std::memset(&cds, 0, sizeof cds);
  if (path_utf8.empty()) {
    cds.dwData = 0x4D445030;  // 'MDP0'：只激活，不开文件
  } else {
    cds.dwData = 0x4D445031;  // 'MDP1'：带 UTF-8 路径
    cds.lpData = const_cast<char *>(path_utf8.c_str());
    cds.cbData = DWORD(path_utf8.size() + 1);  // 含结尾 \0
  }
  DWORD_PTR result = 0;
  if (SendMessageTimeoutW(f.hwnd, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds),
                          SMTO_BLOCK, 3000, &result) == 0)
    return false;  // 目标没应答（忙死了？）：自己启动兜底，别丢请求
  return true;
}

#endif  // _WIN32

/// --register / --unregister 的命令行入口（真正的注册逻辑在 FileAssoc 模块里，
/// 「帮助」菜单里的菜单项也走同一个模块）。
int register_file_types(bool remove) {
  attach_console();
  const bool ok = remove ? fileassoc::unregister_types() : fileassoc::register_types();
  std::printf("%s\n", ok ? (remove ? "mdpad file-type registration removed."
                                   : "registered: .md .markdown .mdown .mkd .mkdn\n"
                                     "右键 .md 文件（Win11 在「显示更多选项」的经典菜单里）\n"
                                     "第一层已有「用 mdpad 编辑」；\n"
                                     "想双击直开：右键 -> 打开方式 -> 选择其他应用 -> mdpad -> 始终，\n"
                                     "文件图标也会变成 mdpad 的图标。")
                         : (remove ? "remove failed." : "register failed."));
  std::fflush(stdout);
  return ok ? 0 : 1;
}

/// 写 24 位 BMP。fl_read_image 给的是 RGB 三字节一行，BMP 要 BGR + 行倒序。
/// 支持从整幅截图里裁一块（cx/cy 是窗口内坐标），方便放大看局部。
bool write_bmp24(const char *path, const unsigned char *rgb, int full_w, int full_h, int cx,
                 int cy, int w, int h) {
  if (!path || !rgb || w <= 0 || h <= 0) return false;
  if (cx < 0 || cy < 0 || cx + w > full_w || cy + h > full_h) return false;
  // fl_read_image 返回 Fl_RGB_Image 风格缓冲：紧密排列（每行 full_w*3，无 padding）。
  // 之前假设 4 字节行对齐——宽 1000 时 full_w*3=3000 恰好 %4==0 掩盖了 bug，
  // 窗口 1858（最大化）时每行错 2 字节，整幅截图斜切。
  const int src_stride = full_w * 3;
  const int stride = ((w * 3 + 3) / 4) * 4;
  const int row_raw = w * 3;
  const int pad = stride - row_raw;
  const std::uint32_t data_size = std::uint32_t(stride) * std::uint32_t(h);
  const std::uint32_t file_size = 54 + data_size;

  FILE *f = std::fopen(path, "wb");
  if (!f) return false;

  unsigned char hdr[54];
  std::memset(hdr, 0, sizeof hdr);
  hdr[0] = 'B';
  hdr[1] = 'M';
  std::memcpy(hdr + 2, &file_size, 4);
  const std::uint32_t off = 54;
  std::memcpy(hdr + 10, &off, 4);
  const std::uint32_t ihs = 40;
  std::memcpy(hdr + 14, &ihs, 4);
  const std::int32_t ww = w, hh = h;
  std::memcpy(hdr + 18, &ww, 4);
  std::memcpy(hdr + 22, &hh, 4);
  const std::uint16_t planes = 1, bpp = 24;
  std::memcpy(hdr + 26, &planes, 2);
  std::memcpy(hdr + 28, &bpp, 2);
  std::memcpy(hdr + 34, &data_size, 4);
  std::fwrite(hdr, 1, sizeof hdr, f);

  std::vector<unsigned char> line(size_t(stride), 0);
  for (int y = h - 1; y >= 0; --y) {
    const unsigned char *src =
        rgb + size_t(cy + y) * size_t(src_stride) + size_t(cx) * 3;
    for (int x = 0; x < w; ++x) {
      line[size_t(x) * 3 + 0] = src[size_t(x) * 3 + 2];
      line[size_t(x) * 3 + 1] = src[size_t(x) * 3 + 1];
      line[size_t(x) * 3 + 2] = src[size_t(x) * 3 + 0];
    }
    for (int i = 0; i < pad; ++i) line[size_t(row_raw) + size_t(i)] = 0;
    std::fwrite(line.data(), 1, size_t(stride), f);
  }
  std::fclose(f);
  return true;
}

void snapshot_cb(void *) {
  if (!g_win || !g_snap) return;
  g_win->flush();
  const int w = g_win->w(), h = g_win->h();
  unsigned char *img = fl_read_image(nullptr, 0, 0, w, h, 0);
  if (img) {
    int cw = g_crop[2] > 0 ? g_crop[2] : w;
    int ch = g_crop[3] > 0 ? g_crop[3] : h;
    if (g_crop[2] > 0 && g_crop[0] + cw > w) { cw = w - g_crop[0]; }
    if (g_crop[3] > 0 && g_crop[1] + ch > h) { ch = h - g_crop[1]; }
    const bool ok = write_bmp24(g_snap, img, w, h, g_crop[0], g_crop[1], cw, ch);
    std::fprintf(stderr, "[snapshot] %s %dx%d@%d,%d %s\n", g_snap, cw, ch, g_crop[0], g_crop[1],
                 ok ? "ok" : "write-failed");
    delete[] img;
  } else {
    std::fprintf(stderr, "[snapshot] fl_read_image 返回空\n");
  }
  std::fflush(stderr);
  Fl::flush();
  std::exit(0);
}

/// 只有「看起来像文档」的参数才当作要打开的文件。
/// 否则命令行里任何一个散落的词（路径以外的）都会触发一次「打不开」弹框——
/// 之前把 --crop 的值 0,40,240,300 当成文件名就是这么来的。
bool looks_like_doc_arg(const char *a) {
  if (!a || !*a) return false;
  std::string s(a);
  const size_t dot = s.find_last_of('.');
  if (dot != std::string::npos) {
    std::string ext = s.substr(dot);
    for (char &c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".md" || ext == ".markdown" || ext == ".mdown" || ext == ".mkd" ||
        ext == ".mkdn" || ext == ".txt")
      return true;
  }
  FILE *f = fl_fopen(a, "rb");  // 文件确实存在也认
  if (f) {
    std::fclose(f);
    return true;
  }
  return false;
}

/// 打开文件挪到第一拍事件循环之后：窗口还没起来就弹模态框会出问题
void boot_cb(void *) {
  if (!g_win) return;
  if (!g_snap) g_win->startup_maximize();  // 上次退出时是最大化：先恢复，再做其余启动动作
  //（--snapshot 不恢复最大化：固定 1000x740 抓图，maximize 会盖掉 resize）
  if (g_theme >= 0) g_win->set_dark(g_theme == 1);
  if (g_reveal >= 0) g_win->set_reveal(g_reveal == 1);
  if (g_typewriter >= 0) g_win->set_typewriter(g_typewriter == 1);
  if (g_source_mode >= 0) g_win->set_source_mode(g_source_mode == 1);
  if (g_zoom != -999) g_win->set_zoom(g_zoom);
  if (g_selftest) {
    const bool ok = g_win->run_format_selftest();
    std::fflush(stderr);
    std::exit(ok ? 0 : 1);
  }
  if (g_geom_selftest > 0) {
    const bool ok = g_win->run_geom_selftest(g_geom_selftest);
    std::fflush(stderr);
    std::exit(ok ? 0 : 1);
  }
  if (g_ctx_selftest) {
    const bool ok = g_win->run_ctx_selftest();
    std::fflush(stderr);
    std::exit(ok ? 0 : 1);
  }
  if (g_path.empty()) g_win->open_startup();
  else g_win->open_path(g_path);
  if (g_goto_block >= 0) g_win->goto_block(g_goto_block);
  if (g_outline_spam > 0) {
    const bool ok = g_win->dev_outline_spam(g_outline_spam);
    std::fflush(stderr);
    std::exit(ok ? 0 : 1);
  }
  if (g_click_spam > 0) {
    const bool ok = g_win->dev_click_spam(g_click_spam);
    std::fflush(stderr);
    std::exit(ok ? 0 : 1);
  }
  if (g_outline_repro) {
    const bool ok = g_win->dev_outline_repro();
    std::fflush(stderr);
    std::exit(ok ? 0 : 1);
  }

  if (!g_insert_image.empty()) g_win->insert_image_file(g_insert_image);
  if (!g_export_html.empty()) {
    const bool ok = g_win->export_html_to(g_export_html);
    std::fflush(stderr);
    std::exit(ok ? 0 : 1);
  }
  if (!g_export_pdf.empty()) {
    const bool ok = g_win->dev_export_pdf(g_export_pdf);
    std::fflush(stderr);
    std::exit(ok ? 0 : 1);
  }
  if (g_find) g_win->dev_find(g_find, g_replace);
  if (g_anchor) g_win->dev_open_link(std::string("#") + g_anchor);
  if (g_select[0] >= 0)
    g_win->dev_select(g_select[0], g_select[1], g_select[2], g_select[3]);
  if (g_zoom_pick >= 0) g_win->dev_zoom_pick(g_zoom_pick);
  if (g_about) g_win->dev_about();
  if (g_snap) Fl::add_timeout(g_snap_delay, snapshot_cb, nullptr);
}

}  // namespace

int main(int argc, char **argv) {
  // --console 是 ASCII，GBK / UTF-8 下比较结果一样，可以先用原始 argv 找出来，
  // 好让后面的日志（包括 args_to_utf8 之前的错误）有地方输出。
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--console") == 0) g_want_console = true;
  }
  if (g_want_console) attach_console();

  // Windows 下 argv 是本地编码（GBK），转成 UTF-8 才能打开中文路径
  argc = Fl::args_to_utf8(argc, argv);

  for (int i = 1; i < argc; ++i) {
    const char *a = argv[i];
    if (std::strcmp(a, "--snapshot") == 0 && i + 1 < argc) {
      g_snap = argv[++i];
    } else if (std::strcmp(a, "--delay") == 0 && i + 1 < argc) {
      g_snap_delay = std::atof(argv[++i]);
    } else if (std::strcmp(a, "--dark") == 0) {
      g_theme = 1;
    } else if (std::strcmp(a, "--light") == 0) {
      g_theme = 0;
    } else if (std::strcmp(a, "--reveal") == 0) {
      g_reveal = 1;
    } else if (std::strcmp(a, "--no-reveal") == 0) {
      g_reveal = 0;
    } else if (std::strcmp(a, "--typewriter") == 0) {
      g_typewriter = 1;
    } else if (std::strcmp(a, "--no-typewriter") == 0) {
      g_typewriter = 0;
    } else if (std::strcmp(a, "--source") == 0) {
      g_source_mode = 1;
    } else if (std::strcmp(a, "--no-source") == 0) {
      g_source_mode = 0;
    } else if (std::strcmp(a, "--export-html") == 0 && i + 1 < argc) {
      g_export_html = argv[++i];
    } else if (std::strcmp(a, "--export-pdf") == 0 && i + 1 < argc) {
      g_export_pdf = argv[++i];
    } else if (std::strcmp(a, "--zoom") == 0 && i + 1 < argc) {
      g_zoom = std::atoi(argv[++i]);
    } else if (std::strcmp(a, "--insert-image") == 0 && i + 1 < argc) {
      g_insert_image = argv[++i];
    } else if (std::strcmp(a, "--crop") == 0 && i + 1 < argc) {
      std::sscanf(argv[++i], "%d,%d,%d,%d", &g_crop[0], &g_crop[1], &g_crop[2], &g_crop[3]);
    } else if (std::strcmp(a, "--help") == 0 || std::strcmp(a, "-h") == 0) {
      g_want_help = true;
    } else if (std::strcmp(a, "--register") == 0) {
      g_want_register = 1;
    } else if (std::strcmp(a, "--unregister") == 0) {
      g_want_register = -1;
    } else if (std::strcmp(a, "--version") == 0) {
      g_want_version = true;
    } else if (std::strcmp(a, "--goto") == 0 && i + 1 < argc) {
      g_goto_block = std::atoi(argv[++i]);
    } else if (std::strcmp(a, "--outline-spam") == 0 && i + 1 < argc) {
      g_outline_spam = std::atoi(argv[++i]);
    } else if (std::strcmp(a, "--click-spam") == 0 && i + 1 < argc) {
      g_click_spam = std::atoi(argv[++i]);
    } else if (std::strcmp(a, "--outline-repro") == 0) {
      g_outline_repro = true;
    } else if (std::strcmp(a, "--selftest") == 0) {
      g_selftest = true;
    } else if (std::strcmp(a, "--ctx-selftest") == 0) {
      g_ctx_selftest = true;
    } else if (std::strcmp(a, "--geom-selftest") == 0 && i + 1 < argc) {
      g_geom_selftest = std::atoi(argv[++i]);
    } else if (std::strcmp(a, "--about") == 0) {
      g_about = true;
    } else if (std::strcmp(a, "--zoom-pick") == 0 && i + 1 < argc) {
      g_zoom_pick = std::atoi(argv[++i]);
    } else if (std::strcmp(a, "--anchor") == 0 && i + 1 < argc) {
      g_anchor = argv[++i];
    } else if (std::strcmp(a, "--select") == 0 && i + 1 < argc) {
      std::sscanf(argv[++i], "%d,%d,%d,%d", &g_select[0], &g_select[1], &g_select[2],
                  &g_select[3]);
    } else if (std::strcmp(a, "--find") == 0 && i + 1 < argc) {
      g_find = argv[++i];
    } else if (std::strcmp(a, "--replace") == 0 && i + 1 < argc) {
      g_replace = argv[++i];
    } else if (a[0] != '-') {
      if (looks_like_doc_arg(a)) g_path = a;
    }
  }

  if (g_want_help) {
    show_usage();
    return 0;
  }
  if (g_want_version) {
    std::printf("mdpad %s\n", MDPAD_VERSION);
    std::fflush(stdout);
    return 0;
  }
#ifdef _WIN32
  if (g_want_register != 0) return register_file_types(g_want_register < 0);
#endif

  // 单实例：正常 GUI 启动时，把文件转发给已在运行的 mdpad（那里开新标签）
  // 然后退出。无人值守模式（自检/快照/导出）和 --console 调试不受影响，
  // 否则脚本永远等不到自己的进程，多进程调试也没法做。
  const bool headless =
      g_selftest || g_ctx_selftest || g_snap != nullptr || g_geom_selftest > 0 ||
      g_outline_spam > 0 || g_click_spam > 0 || g_outline_repro ||
      !g_export_html.empty() || !g_export_pdf.empty() || !g_insert_image.empty() ||
      g_goto_block >= 0 || g_about || g_zoom_pick >= 0 || g_anchor != nullptr ||
      g_select[0] >= 0 || g_find != nullptr;
#ifdef _WIN32
  if (!headless && !g_want_console && forward_to_running_instance(g_path)) return 0;
#endif

  Fl::scheme("gtk+");
  mdpad::register_fonts();

  AppWindow win;
  g_win = &win;
  // 无人值守时不弹模态框：一弹就把事件循环堵死，脚本永远等不到退出。
  win.set_quiet(g_snap != nullptr || g_selftest);
  // 不把 argv 交给 show()：FLTK 会把不认识的 -xxx 当成自己的选项，
  // 弹一个 "options are: -bg2 -bg -di ..." 的错误框。我们自己已经解析完了。
  win.show();

  // 单实例接收端：接管窗口过程，接第二实例发来的文件路径
  win.install_ipc();

#ifdef _WIN32
  // exe 里的图标资源只够资源管理器用；顶层窗口得自己换 hIcon，
  // 否则标题栏、任务栏和 Alt+Tab 上显示的是 FLTK 的默认空白图标。
  if (HWND hwnd = fl_xid(&win)) {
    auto load = [](int cx, int cy) {
      return (HICON)LoadImage(GetModuleHandle(nullptr), MAKEINTRESOURCE(MDPAD_ICON_ID),
                              IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR);
    };
    if (HICON big = load(GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON)))
      SendMessage(hwnd, WM_SETICON, ICON_BIG, (LPARAM)big);
    else
      std::fprintf(stderr, "[icon] 大图标加载失败（资源 ID %d）\n", MDPAD_ICON_ID);
    if (HICON small = load(GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON)))
      SendMessage(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)small);
  }
#endif

  // 截图时用固定位置和大小：窗口比屏幕大或有一部分在屏幕外时，
  // fl_read_image 从窗口 DC 里读到的是残帧，图会糊成一团。
  if (g_snap) win.resize(60, 40, 1000, 740);

  Fl::add_timeout(0.02, boot_cb, nullptr);
  return Fl::run();
}
