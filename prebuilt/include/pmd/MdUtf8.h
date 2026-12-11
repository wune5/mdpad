// MdUtf8.h - UTF-8 字符/字节换算
//
// 控件的所有位置都以「字符」为单位（用户看到的一个字），而源码、样式缓冲区
// 都以「字节」为单位（UTF-8 一个汉字 3 字节）。这两套单位在本文件里互相换算。
//
// 只依赖 fl_utf8len1()，不做完整性校验：调用方保证传入的是合法 UTF-8
// （md4c 输出的文本总是合法的；非法字节按 1 字节前进来兜底）。

#ifndef PMD_MD_UTF8_H
#define PMD_MD_UTF8_H

namespace pmd {

/// 字节长度为 len 的 UTF-8 串里有多少个字符。
int utf8_char_count(const char *s, int len);

/// 前 chars 个字符占多少字节。chars 超过总字符数时返回 len。
int utf8_byte_offset(const char *s, int len, int chars);

/// 前 bytes 个字节里有几个**完整**字符。bytes 落在多字节字符中间时，
/// 那个字符不计入（返回它之前为止的字符数）。
int utf8_char_offset(const char *s, int len, int bytes);

/// 该码位是否属于 CJK / 全角区段（排版时用来决定两端对齐与强制断行）。
bool is_cjk_codepoint(unsigned cp);

/// 解出 s 开头那个字符的码位，*bytes 返回它占的字节数（畸形序列按 1 字节、
/// 码位为 0xFFFD 兜底）。词移动要按码位分类，不能只看首字节。
unsigned utf8_decode(const char *s, int len, int *bytes);

}  // namespace pmd

#endif  // PMD_MD_UTF8_H
