#pragma once
// ============================================================================
// fltk_ime —— 给 FLTK 自绘控件用的 Windows TSF 客户端引擎
// ----------------------------------------------------------------------------
// 从 FLTK 源码（commit f3e63293a + 2b783e97f）移植并独立成库，脱离 FLTK 源码
// 改动。任何自绘控件只要实现「上报插入点矩形 + 上报编辑文本 + 接住提交回调」
// 三件事就能接入，由本库统一提供：
//   - ITextStoreACP 文本存储（微软拼音组合/选字/拼音缓冲）
//   - GetTextExt 组合窗口与候选框定位（仅此接口决定微软拼音候选框位置）
//   - 组合生命周期监听 + 50ms 轮询兜底（Enter/Esc 结束时上屏残留拼音）
//   - 窗口消息钩子：组合中抑制文本类按键、Enter/Esc 先上屏残留拼音再放行
//   - IMM32 兜底（不走 TSF 的输入法也能定位组合窗与候选框）
//
// 注意：微软拼音的 Enter 只派发 keyup、不派发 WM_KEYDOWN，所以组合结束必须
// 轮询；AdviseSink 在 context 未就绪时返回 TF_E_NOLAYOUT，也是轮询兜底的原因。
//
// ---------------------------------------------------------------------------
// 状态只有一份，但**不在这份头文件里**
// ---------------------------------------------------------------------------
// 引擎状态（text store、待派发提交、TSF 的 ThreadMgr/DocumentMgr/Context）是
// 进程级单例，全部收在 tsf_ime.cpp 的匿名命名空间里；头文件对外只有 Client。
// 这不是"还能不能多实例"的问题 —— ITfThreadMgr 本身就是**线程级**对象、全线程
// 只有一个焦点文档，两个独立引擎必然互抢焦点（症状是打不出中文）。所以：
//   1) 本库在整个进程里**只能有一份 .cpp**。tsf_ime.cpp 里有一个外部符号护栏，
//      两份编进同一个二进制会直接 LNK2005，而不是运行时偶发失灵；
//   2) 也只能在 UI 线程调用（TSF 要 STA + 消息泵，提交由模块自己 Fl::awake 回主
//      循环派发），跨线程调用在 Debug 下会断言。
//
// ---------------------------------------------------------------------------
// 用法：一个可编辑控件一个 Client
// ---------------------------------------------------------------------------
//   class MyEdit : public Fl_Widget {
//     fltk_ime::Client ime_{&MyEdit::on_commit, this};   // 构造只记回调，不激活
//     static void on_commit(const char *utf8, int cursor, void *user);
//
//     int handle(int e) override {
//       switch (e) {
//       case FL_FOCUS:    ime_.focus(true);  break;   // 注册回调
//       case FL_UNFOCUS:  ime_.focus(false); break;   // 注销 + 停用 TSF
//       case FL_KEYBOARD:
//         if (ime_.composition()[0]) { /* Enter/Esc 的特殊语义自己定 */ }
//         ime_.spot(x, y, w, h, fl_xid(window()), hfont);  // 光标动了就上报
//         ime_.text(buffer, sel0, sel1, cursor);
//         break;
//       }
//     }
//   };
//
// 只有「当前持有回调」的 Client 的 spot()/text() 会生效，其余静默丢弃 ——
// 同一进程里多个控件（终端、行内编辑框、Markdown 视图）并存时，非焦点控件的
// 一次误调用不会再清掉对方正在组合的拼音。
// ============================================================================

namespace fltk_ime {

// 提交回调：text store 内容变化时回调应用。
//   utf8        全量文本（UTF-8，含已确认汉字 + 末尾组合拼音）
//   byte_cursor 光标位置的 UTF-8 字节偏移；-1 表示组合被 Enter/Esc 结束，
//               utf8 即残留组合拼音，需直接上屏（Enter 附带回车）
//   user        构造 Client 时传入的身份指针
typedef void (*CommitCallback)(const char *utf8, int byte_cursor, void *user);

// 一个可编辑控件对应的输入法会话。非拷贝、可作成员（含 in-class 初始化，
// 因为构造只记录回调与身份，不触碰任何全局状态）。
class Client {
public:
    Client(CommitCallback cb, void *owner);
    // 析构若仍持有焦点会自动 focus(false)：漏写配对调用不再留下僵尸 store
    ~Client();

    Client(const Client &) = delete;
    Client &operator=(const Client &) = delete;

    // 取得/交出输入法焦点。true = 注册回调（TSF 仍由后续 text() 首次激活，
    // 这样上报的窗口与插入点一定是就绪的）；false = 注销回调并停用它。
    // 交出时若回调已被别的 Client 抢走，不会误清对方。
    void focus(bool on);

    // 上报插入点矩形（父窗口客户区坐标），GetTextExt 用它定位组合窗与候选框。
    //   x/y  插入点（拼音条左对齐光标处）；w 组合区绘制宽度；h 光标行高
    //        （候选框显示在 (x, y+h) 行底部下方）
    //   hwnd 顶层窗口句柄（GetScreenExt/GetWnd 使用）
    //   font 测宽用的 GDI 字体（传光标处那个字体，别用系统 GUI 字体，否则候选框错位）
    // 非焦点 Owner 调用无效。
    void spot(int x, int y, int w, int h, void *hwnd, void *font = nullptr);

    // 上报当前编辑文本与选区/光标（均为 UTF-8 字节偏移），同步 text store。
    // 首次调用会激活 TSF。
    // ★ 传**光标附近**的文本，不要传整篇文档：组合串宽度是按 text store 前缀
    //   用单个字体量的（get_text_ext），几十万字符的文档每次按键都全量量一遍，
    //   打字会掉帧，而且混排样式本来也量不准。行内编辑器传整行、终端传整屏即可。
    // 非焦点 Owner 调用无效。
    void text(const char *utf8, int sel_byte_start, int sel_byte_end, int cursor_byte);

    // 返回当前组合拼音（纯 ASCII，UTF-8，已过滤声符）；无组合时返回空串。
    // 供应用内联绘制拼音覆盖层（配色见 ime_overlay.h）。返回指针在下一次调用前有效。
    const char *composition() const;

    // 把 text store 全部视为已确认文本（清除组合拼音区）。拼音上屏后调用。
    void clear_composition();

    // 发送 IME 功能键（Shift+Space 全/半角、Ctrl+Space 开关、Ctrl+. 标点切换等）。
    // 仅在无组合态时有效；vk 用 Win32 虚拟键码（VK_SPACE 之类）。
    void send_key(unsigned vk, bool shift, bool ctrl);

    // 当前是否就是引擎认的那个 Client（多控件共用时用来决定要不要画覆盖层）。
    bool is_owner() const;

private:
    CommitCallback cb_;
    void *owner_;
    bool focused_;
};

}  // namespace fltk_ime
