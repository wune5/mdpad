// DocFile.h - 文件读写与编码策略
//
// 内部一律用「UTF-8 + LF」：md4c、pmd、FLTK 都按这个假设工作。
// 打开时按 BOM / 合法性探测原编码与换行，保存时再还原回去——
// 用户拿 GBK 的旧文件进来，存回去还得是 GBK，不然下次用别的编辑器打开就乱码。

#ifndef MDPAD_DOC_FILE_H
#define MDPAD_DOC_FILE_H

#include <string>

namespace mdpad {

/// 一次打开的结果。text 已经是内部格式（UTF-8 + LF）。
struct LoadedDoc {
  bool ok = false;
  std::string text;
  std::string error;
  bool bom = false;              ///< 原文件带 UTF-8 BOM
  std::string codepage = "UTF-8";  ///< "UTF-8" 或 "GBK"（保存时转回去）
  std::string eol = "\n";        ///< 原文件换行："\n" 或 "\r\n"
};

LoadedDoc load_doc(const std::string &path);

/// 把内部文本按原编码/换行写回。err 非空时带失败原因。
bool save_doc(const std::string &path, const std::string &text, bool bom,
              const std::string &codepage, const std::string &eol, std::string *err);

/// 字数统计。chars 是字符数（不含换行），words 按「CJK 一字 = 一词、拉丁连续串 = 一词」算，
/// 和 Typora 的「字数」口径一致。
struct TextStats {
  int chars = 0;
  int words = 0;
  int lines = 1;
};
TextStats text_stats(const std::string &utf8);

/// 前 n 个字节里有多少个 UTF-8 字符（用来算列号）
int utf8_count(const char *p, int n);

std::string dir_name(const std::string &path);
std::string file_name(const std::string &path);
std::string with_thousands(long v);

}  // namespace mdpad

#endif  // MDPAD_DOC_FILE_H
