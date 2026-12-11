// FileAssoc.h - 文件类型关联（Windows 注册表，只写 HKCU）
//
// 注册一个带 DefaultIcon 的正式 ProgId（mdpad.md），让「用 mdpad 打开」之后
// 资源管理器里的文件图标正确——直接用系统的「打开方式」记下的是
// Applications\mdpad.exe 这种裸条目，没有图标信息。

#ifndef MDPAD_FILEASSOC_H
#define MDPAD_FILEASSOC_H

namespace fileassoc {

/// 注册默认打开方式相关条目：ProgId(mdpad.md)、Applications\mdpad.exe、
/// 各扩展名的 OpenWithProgids。幂等；不抢已有默认关联（UserChoice 只能
/// 用户在资源管理器里选）。
bool register_default_assoc();

/// 注册右键第一层动词「用 mdpad 编辑」（SystemFileAssociations，无论默认
/// 关联是谁都显示）。幂等。
bool register_context_menu();

/// 注册全部（上面两组一起）。--register / 应用首次注册用。幂等。
bool register_types();

/// 各自撤销。幂等。
bool unregister_default_assoc();
bool unregister_context_menu();
bool unregister_types();

/// 各自的状态查询（菜单开关靠它决定显示「注册」还是「撤销」）。
bool default_open_registered();
bool context_menu_registered();

/// mdpad 是否已是 .md 的默认应用（读 UserChoice 的 ProgId——哈希保护的
/// 那一层，只有用户在系统对话框里点「始终」才会写）。菜单用它区分
/// 「已注册未默认」和「已是默认」两种状态。
bool is_default_open();

}  // namespace fileassoc

#endif  // MDPAD_FILEASSOC_H
