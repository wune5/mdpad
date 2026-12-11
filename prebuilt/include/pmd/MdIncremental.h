// MdIncremental.h - 增量重解析
//
// md4c 没有增量接口，所以这里的「增量」不是增量解析器，而是：
//   找一个能把源码切成两段独立解析的位置，只把改动附近那一段当整篇文档解析，
//   再把结果拼接回 Document 的块数组。
//
// 为什么可以这么切：CommonMark 的块级解析是逐行状态机，状态 = 已打开的容器栈 +
// 当前叶块 + 围栏信息。某一行行首时如果这个状态是空的，那么从这一行往后解析的
// 结果与「把这段文本单独当一篇文档」完全相同——块解析不向左看。
//
// 怎么找这个位置：不从 md4c 内部拿状态（它不暴露），而是从**上一次解析的块序列**
// 反推。判据见 is_seam()。
//
// 已知的全局状态：link reference definition（`[ref]: url`）和脚注定义由 md4c 在
// 正式解析前扫全文收集，片段只看得到窗口内，链接会退化成纯文本。文档里出现
// `]:` 就整篇走老路。

#ifndef PMD_MD_INCREMENTAL_H
#define PMD_MD_INCREMENTAL_H

#include <string>

#include "MdDocument.h"
#include "MdParser.h"

namespace pmd {

/// 一次改动。调用时 Document::source 必须**已经是改好的内容**，
/// 这里只根据它推算窗口、重解析、拼回去。
struct EditPatch {
  int offset = 0;      ///< 改动起点（新坐标）
  int remove_len = 0;  ///< 删掉多少字节（旧内容的长度）
  int insert_len = 0;  ///< 插入多少字节
};

/// 窗口大小限制。
/// 太小不值当：切点离改动太近会频繁扩窗，而且窗口越小越容易落进「状态还开着」
/// 的情况；太大就白做了。8 KB 的片段解析约 0.35 ms。
struct IncLimits {
  int min_window = 8 * 1024;
  int max_window = 256 * 1024;
};

/// 一次增量重解析的明细，给打点和测试用。
struct IncStats {
  bool used = false;
  const char *fallback = nullptr;  ///< 没走增量的原因，见 .cpp 里的字面量
  int window_begin = 0;            ///< 窗口起点（新坐标）
  int window_end = 0;              ///< 窗口终点（新坐标）
  int first_block = 0;              ///< 被替换的块区间 [first_block, first_block+dropped)
  int blocks_dropped = 0;
  int blocks_added = 0;
  int block_delta = 0;             ///< 后面所有块的索引要平移这么多
  /// 自检没过、已经由本函数内部退回全量重解析。调用方不必再 reparse 一次。
  bool reparsed = false;
};

/// 尝试增量重解析。
///
/// 成功返回 true，doc 的 blocks / line_offsets 已经是新内容；失败返回 false 且
/// **doc 一个字节都没动**，调用方应当回退到 reparse()。
///
/// 前提：opt.blank_lines 必须为 true（只读模式没有空行块，找不到切点）。
bool reparse_incremental(Document *doc, const EditPatch &patch, const ParseOptions &opt,
                         const IncLimits &limits, IncStats *stats);

/// 源码里是否存在全局引用定义（`[ref]: url` / `[^fn]: ...`）。
/// 存在就不能用增量：解析片段时看不到窗口外的定义。
bool has_reference_definitions(const std::string &src);

}  // namespace pmd

#endif  // PMD_MD_INCREMENTAL_H
