#include "DocFile.h"

#include <FL/fl_utf8.h>  // fl_fopen：UTF-8 路径

#include <cctype>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#endif

namespace mdpad {
namespace {

/// 严格一点的 UTF-8 合法性检查：拒绝过长编码、代理区和超范围码位。
/// 用它区分「UTF-8 文件」和「GBK 文件」——中文 Windows 上后者很常见。
bool utf8_valid(const char *p, size_t n) {
  size_t i = 0;
  while (i < n) {
    const unsigned char c = static_cast<unsigned char>(p[i]);
    int need = 0;
    unsigned cp = 0;
    if (c < 0x80) {
      ++i;
      continue;
    } else if ((c & 0xE0) == 0xC0) {
      need = 1;
      cp = c & 0x1Fu;
    } else if ((c & 0xF0) == 0xE0) {
      need = 2;
      cp = c & 0x0Fu;
    } else if ((c & 0xF8) == 0xF0) {
      need = 3;
      cp = c & 0x07u;
    } else {
      return false;
    }
    if (i + size_t(need) >= n) return false;
    for (int k = 1; k <= need; ++k) {
      const unsigned char t = static_cast<unsigned char>(p[i + size_t(k)]);
      if ((t & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (t & 0x3Fu);
    }
    if (need == 1 && cp < 0x80) return false;                       // 过长编码
    if (need == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) return false;
    if (need == 3 && (cp < 0x10000 || cp > 0x10FFFF)) return false;
    i += size_t(need) + 1;
  }
  return true;
}

#ifdef _WIN32
std::string cp_to_utf8(const std::string &s, unsigned cp) {
  if (s.empty()) return std::string();
  const int wn = MultiByteToWideChar(cp, 0, s.data(), int(s.size()), nullptr, 0);
  if (wn <= 0) return std::string();
  std::wstring w(size_t(wn), L'\0');
  MultiByteToWideChar(cp, 0, s.data(), int(s.size()), &w[0], wn);
  const int un = WideCharToMultiByte(CP_UTF8, 0, w.data(), wn, nullptr, 0, nullptr, nullptr);
  if (un <= 0) return std::string();
  std::string u(size_t(un), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), wn, &u[0], un, nullptr, nullptr);
  return u;
}

std::string utf8_to_cp(const std::string &s, unsigned cp) {
  if (s.empty()) return std::string();
  const int wn = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  if (wn <= 0) return std::string();
  std::wstring w(size_t(wn), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], wn);
  const int rn = WideCharToMultiByte(cp, 0, w.data(), wn, nullptr, 0, nullptr, nullptr);
  if (rn <= 0) return std::string();
  std::string r(size_t(rn), '\0');
  WideCharToMultiByte(cp, 0, w.data(), wn, &r[0], rn, nullptr, nullptr);
  return r;
}
#endif

bool is_cjk(unsigned cp) {
  return (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7AF) ||
         (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFF00 && cp <= 0xFF65) ||
         (cp >= 0x20000 && cp <= 0x2FA1F);
}

}  // namespace

LoadedDoc load_doc(const std::string &path) {
  LoadedDoc r;
  FILE *fp = fl_fopen(path.c_str(), "rb");
  if (!fp) {
    r.error = "打不开文件（路径不存在或没有权限）";
    return r;
  }
  std::string buf;
  char tmp[16384];
  size_t n;
  while ((n = std::fread(tmp, 1, sizeof tmp, fp)) > 0) buf.append(tmp, n);
  std::fclose(fp);

  if (buf.size() >= 2) {
    const unsigned char a = static_cast<unsigned char>(buf[0]);
    const unsigned char b = static_cast<unsigned char>(buf[1]);
    if ((a == 0xFF && b == 0xFE) || (a == 0xFE && b == 0xFF)) {
      r.error = "暂不支持 UTF-16 编码的文件";
      return r;
    }
  }
  if (buf.size() >= 3 && static_cast<unsigned char>(buf[0]) == 0xEF &&
      static_cast<unsigned char>(buf[1]) == 0xBB && static_cast<unsigned char>(buf[2]) == 0xBF) {
    buf.erase(0, 3);
    r.bom = true;
  }

  if (buf.empty() || utf8_valid(buf.data(), buf.size())) {
    r.codepage = "UTF-8";
  } else {
#ifdef _WIN32
    std::string conv = cp_to_utf8(buf, CP_ACP);
    if (conv.empty()) {
      r.error = "文件既不是合法 UTF-8，也无法按本地编码解码";
      return r;
    }
    buf.swap(conv);
    r.codepage = "GBK";
#else
    r.error = "文件不是合法 UTF-8";
    return r;
#endif
  }

  // 换行：原文件用 CRLF 就记下来，内部统一成 LF（否则编辑插入的 \n 会和它混在一起）
  if (buf.find("\r\n") != std::string::npos) {
    r.eol = "\r\n";
    std::string norm;
    norm.reserve(buf.size());
    for (size_t i = 0; i < buf.size(); ++i) {
      if (buf[i] == '\r' && i + 1 < buf.size() && buf[i + 1] == '\n') continue;
      norm.push_back(buf[i]);
    }
    buf.swap(norm);
  }

  r.text.swap(buf);
  r.ok = true;
  return r;
}

bool save_doc(const std::string &path, const std::string &text, bool bom,
              const std::string &codepage, const std::string &eol, std::string *err) {
  std::string out;
  if (eol != "\n") {
    out.reserve(text.size() + text.size() / 20);
    for (char c : text) {
      if (c == '\n') out += eol;
      else out.push_back(c);
    }
  } else {
    out = text;
  }

  if (codepage != "UTF-8") {
#ifdef _WIN32
    std::string conv = utf8_to_cp(out, CP_ACP);
    if (conv.empty() && !out.empty()) {
      if (err) *err = "转成本地编码失败（文件里有该编码表示不了的字符）";
      return false;
    }
    out.swap(conv);
#else
    if (err) *err = "不支持把文件存成非 UTF-8 编码";
    return false;
#endif
  }

  if (bom) out.insert(0, "\xEF\xBB\xBF");

  FILE *fp = fl_fopen(path.c_str(), "wb");
  if (!fp) {
    if (err) *err = "写不了文件（只读或没有权限）";
    return false;
  }
  const size_t wrote = out.empty() ? 0 : std::fwrite(out.data(), 1, out.size(), fp);
  const bool flushed = std::fflush(fp) == 0;
  std::fclose(fp);
  if (wrote != out.size() || !flushed) {
    if (err) *err = "写入不完整（磁盘已满？）";
    return false;
  }
  return true;
}

TextStats text_stats(const std::string &s) {
  TextStats st;
  size_t i = 0;
  bool in_word = false;
  while (i < s.size()) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    unsigned cp = c;
    int len = 1;
    if (c >= 0xF0) {
      cp = c & 0x07u;
      len = 4;
    } else if (c >= 0xE0) {
      cp = c & 0x0Fu;
      len = 3;
    } else if (c >= 0xC0) {
      cp = c & 0x1Fu;
      len = 2;
    }
    for (int k = 1; k < len && i + size_t(k) < s.size(); ++k)
      cp = (cp << 6) | (static_cast<unsigned char>(s[i + size_t(k)]) & 0x3Fu);
    i += size_t(len);

    if (cp == '\n') {
      st.lines++;
      in_word = false;
      continue;
    }
    if (cp == '\r') continue;
    st.chars++;
    if (is_cjk(cp)) {
      st.words++;
      in_word = false;
    } else if ((cp < 0x80 && (std::isalnum(int(cp)) || cp == '_')) || cp >= 0x80) {
      if (!in_word) {
        st.words++;
        in_word = true;
      }
    } else {
      in_word = false;
    }
  }
  return st;
}

int utf8_count(const char *p, int n) {
  int c = 0;
  for (int i = 0; i < n; ++i)
    if ((static_cast<unsigned char>(p[i]) & 0xC0) != 0x80) ++c;
  return c;
}

std::string dir_name(const std::string &path) {
  const size_t cut = path.find_last_of("/\\");
  return cut == std::string::npos ? std::string() : path.substr(0, cut);
}

std::string file_name(const std::string &path) {
  const size_t cut = path.find_last_of("/\\");
  return cut == std::string::npos ? path : path.substr(cut + 1);
}

std::string with_thousands(long v) {
  std::string s = std::to_string(v < 0 ? -v : v);
  std::string out;
  out.reserve(s.size() + s.size() / 3);
  for (size_t i = 0; i < s.size(); ++i) {
    if (i && (s.size() - i) % 3 == 0) out.push_back(',');
    out.push_back(s[i]);
  }
  return v < 0 ? "-" + out : out;
}

}  // namespace mdpad
