// FileAssoc.cpp - 文件类型关联的实现（仅 Windows）
//
// 细节见头文件。要点：
// - 只写 HKCU\Software\Classes，不需要管理员权限
// - ProgId 里带 DefaultIcon，关联后文件图标才是 mdpad 的图标
// - 扩展名只挂 OpenWithProgids，不动默认 ProgId；真正的默认（UserChoice）
//   由 Windows 加哈希保护，第三方程序写不了，得引导用户在资源管理器里选一次

#include "FileAssoc.h"

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <FL/fl_utf8.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace fileassoc {

namespace {

const char *const kExts[] = {".md", ".markdown", ".mdown", ".mkd", ".mkdn", nullptr};

std::wstring exe_path_w() {
  wchar_t buf[MAX_PATH + 2] = {};
  const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH + 1);
  return std::wstring(buf, n);
}

std::wstring utf8_to_wide(const char *s) {
  const size_t len = std::strlen(s);
  const unsigned n = fl_utf8toUtf16(s, unsigned(len), nullptr, 0);
  // fl_utf8toUtf16 写满 dstlen-1 就截断加终结符，缓冲得多给一格
  std::wstring out(size_t(n) + 1, L'\0');
  fl_utf8toUtf16(s, unsigned(len), reinterpret_cast<unsigned short *>(&out[0]), n + 1);
  out.resize(n);
  return out;
}

bool reg_set_str(HKEY root, const std::wstring &path, const wchar_t *name,
                 const std::wstring &value) {
  HKEY key = nullptr;
  if (RegCreateKeyExW(root, path.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE,
                      nullptr, &key, nullptr) != ERROR_SUCCESS)
    return false;
  const LONG rc = RegSetValueExW(key, name, 0, REG_SZ,
                                 reinterpret_cast<const BYTE *>(value.c_str()),
                                 unsigned((value.size() + 1) * sizeof(wchar_t)));
  RegCloseKey(key);
  return rc == ERROR_SUCCESS;
}

bool reg_del_tree(HKEY root, const std::wstring &path) {
  return RegDeleteTreeW(root, path.c_str()) == ERROR_SUCCESS ||
         RegDeleteKeyW(root, path.c_str()) == ERROR_SUCCESS;
}

bool reg_del_value(HKEY root, const std::wstring &path, const wchar_t *name) {
  HKEY key = nullptr;
  if (RegOpenKeyExW(root, path.c_str(), 0, KEY_WRITE, &key) != ERROR_SUCCESS) return false;
  const LONG rc = RegDeleteValueW(key, name);
  RegCloseKey(key);
  return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND;
}

}  // namespace

bool register_default_assoc() {
  const std::wstring exe = exe_path_w();
  const std::wstring progid = L"Software\\Classes\\mdpad.md";
  const std::wstring cmd = L"\"" + exe + L"\" \"%1\"";
  const std::wstring icon = L"\"" + exe + L"\",0";
  bool ok = true;

  ok &= reg_set_str(HKEY_CURRENT_USER, progid, nullptr, L"mdpad Markdown 文档");
  ok &= reg_set_str(HKEY_CURRENT_USER, progid + L"\\shell\\open\\command", nullptr, cmd);
  ok &= reg_set_str(HKEY_CURRENT_USER, progid + L"\\DefaultIcon", nullptr, icon);
  // 让「打开方式」列表里直接出现 mdpad（即使还没建立关联）
  ok &= reg_set_str(
      HKEY_CURRENT_USER,
      L"Software\\Classes\\Applications\\mdpad.exe\\shell\\open\\command", nullptr, cmd);

  for (const char *const ext : kExts) {
    if (!ext) break;  // 列表以 nullptr 结尾
    const std::wstring wext = utf8_to_wide(ext);
    // 只加 openwithprogid，不动默认 ProgId（不抢占系统里已有的关联）
    ok &= reg_set_str(HKEY_CURRENT_USER, L"Software\\Classes\\" + wext + L"\\OpenWithProgids",
                      L"mdpad.md", L"");
  }

  // RegisteredApplications：登记 Capabilities（声明支持哪些扩展名）后，
  // Windows 设置 -> 应用 -> 默认应用 -> mdpad 会出现「设为默认值」按钮，
  // 用户点一下由 Windows 把这些扩展名的 UserChoice 一次写齐——程序自己写
  // UserChoice 有哈希保护，这是系统提供的合法批量入口（Chrome/Notepad++ 同款）。
  const std::wstring caps = L"Software\\mdpad\\Capabilities";
  ok &= reg_set_str(HKEY_CURRENT_USER, caps, L"ApplicationName", L"mdpad");
  ok &= reg_set_str(HKEY_CURRENT_USER, caps, L"ApplicationDescription",
                    utf8_to_wide("Typora 风格的 Markdown 编辑器"));
  for (const char *const ext : kExts) {
    if (!ext) break;
    // FileAssociations 的值名就是扩展名（.md=mdpad.md）
    const std::wstring wext = utf8_to_wide(ext);
    ok &= reg_set_str(HKEY_CURRENT_USER, caps + L"\\FileAssociations",
                      wext.c_str(), L"mdpad.md");
  }
  ok &= reg_set_str(HKEY_CURRENT_USER, L"Software\\RegisteredApplications",
                    L"mdpad", caps);
  return ok;
}

bool register_context_menu() {
  const std::wstring exe = exe_path_w();
  const std::wstring cmd = L"\"" + exe + L"\" \"%1\"";
  const std::wstring icon = L"\"" + exe + L"\",0";
  const std::wstring verb = utf8_to_wide("用 mdpad 编辑");
  bool ok = true;
  for (const char *const ext : kExts) {
    if (!ext) break;
    const std::wstring wext = utf8_to_wide(ext);
    // 右键第一层固定入口，挂在 SystemFileAssociations 下：无论默认关联是谁都显示。
    // 挂 ProgId 要等用户设默认，挂扩展名键会被默认 ProgID 的动词屏蔽（Typora 这类
    // 永远有 shell\open），只有这里是专门给「按扩展名加菜单项」用的。
    // Win11 新右键菜单不收注册表动词，入口出现在「显示更多选项」的经典菜单里。
    const std::wstring vkey =
        L"Software\\Classes\\SystemFileAssociations\\" + wext + L"\\shell\\mdpad";
    ok &= reg_set_str(HKEY_CURRENT_USER, vkey, L"MUIVerb", verb);
    ok &= reg_set_str(HKEY_CURRENT_USER, vkey, L"Icon", icon);
    ok &= reg_set_str(HKEY_CURRENT_USER, vkey + L"\\command", nullptr, cmd);
  }
  return ok;
}

bool register_types() {
  return register_default_assoc() && register_context_menu();
}

bool unregister_default_assoc() {
  const std::wstring progid = L"Software\\Classes\\mdpad.md";
  bool ok = reg_del_tree(HKEY_CURRENT_USER, progid);
  ok &= reg_del_value(HKEY_CURRENT_USER, L"Software\\RegisteredApplications",
                      L"mdpad");  // 设置页里的应用登记
  reg_del_tree(HKEY_CURRENT_USER, L"Software\\mdpad");  // Capabilities 树
  for (const char *const ext : kExts) {
    if (!ext) break;
    const std::wstring wext = utf8_to_wide(ext);
    ok &= reg_del_value(HKEY_CURRENT_USER, L"Software\\Classes\\" + wext,
                        L"mdpad.md");  // openwithprogid
  }
  return ok;
}

bool unregister_context_menu() {
  bool ok = true;
  for (const char *const ext : kExts) {
    if (!ext) break;
    const std::wstring wext = utf8_to_wide(ext);
    ok &= reg_del_tree(HKEY_CURRENT_USER,
                       L"Software\\Classes\\SystemFileAssociations\\" + wext +
                           L"\\shell\\mdpad");  // 右键第一层动词
    // RegDeleteKeyW 只删空键：shell 下还有别的程序的动词、或扩展名键还有别的
    // 内容时删不动，正好原样留着，不会误伤；只有我们留下的空壳会被清掉。
    RegDeleteKeyW(HKEY_CURRENT_USER,
                  (L"Software\\Classes\\SystemFileAssociations\\" + wext + L"\\shell")
                      .c_str());
    RegDeleteKeyW(HKEY_CURRENT_USER,
                  (L"Software\\Classes\\SystemFileAssociations\\" + wext).c_str());
  }
  return ok;
}

bool unregister_types() {
  return unregister_default_assoc() && unregister_context_menu();
}

bool default_open_registered() {
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER,
                    L"Software\\Classes\\mdpad.md\\shell\\open\\command", 0,
                    KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
    return false;
  const LONG rc = RegQueryValueExW(key, nullptr, nullptr, nullptr, nullptr, nullptr);
  RegCloseKey(key);
  return rc == ERROR_SUCCESS;
}

bool context_menu_registered() {
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER,
                    L"Software\\Classes\\SystemFileAssociations\\.md\\shell\\mdpad", 0,
                    KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
    return false;
  RegCloseKey(key);
  return true;
}

bool is_default_open() {
  // UserChoice 才是真正的「默认」（哈希保护、只能用户在系统对话框里设）。
  // 按主扩展名 .md 判定；.markdown 等 4 个扩展名各有各的 UserChoice，
  // 用户在选择框里对哪个文件点「始终」就设哪个。
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER,
                    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer"
                    L"\\FileExts\\.md\\UserChoice",
                    0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
    return false;
  wchar_t progid[64] = {};
  DWORD size = sizeof progid;
  const LONG rc =
      RegQueryValueExW(key, L"ProgId", nullptr, nullptr, (BYTE *)progid, &size);
  RegCloseKey(key);
  return rc == ERROR_SUCCESS && wcscmp(progid, L"mdpad.md") == 0;
}

}  // namespace fileassoc

#else  // !_WIN32

namespace fileassoc {
bool register_default_assoc() { return false; }
bool register_context_menu() { return false; }
bool register_types() { return false; }
bool unregister_default_assoc() { return false; }
bool unregister_context_menu() { return false; }
bool unregister_types() { return false; }
bool default_open_registered() { return false; }
bool context_menu_registered() { return false; }
bool is_default_open() { return false; }
}  // namespace fileassoc

#endif  // _WIN32
