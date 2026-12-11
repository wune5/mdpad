cmake_minimum_required(VERSION 3.16)
project(mdpad VERSION 0.2.6 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if (MSVC)
  # 源码是 UTF-8，中文字面量按 UTF-8 进目标文件
  add_compile_options(/utf-8 /W3)
  # C4819：含非 ASCII 字符时的误报，/utf-8 已保证解码正确
  add_compile_options(/wd4819)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

# 版本号单一来源：本文件。代码里用 MDPAD_VERSION。
add_compile_definitions(MDPAD_VERSION="${PROJECT_VERSION}")

# --- 依赖：pmd 控件 + FLTK -------------------------------------------------
# 仓库自带 prebuilt/ 静态包，clone 下来直接能编。
# 本地开发想接源码时，删掉 prebuilt/lib/pmd.lib 或加 -DPMD_SRC_DIR=...，
# 就回退到源码路径（pmd 源码不在本仓库，按 pyle 的私有仓库走）。
set(PMD_PREBUILT "${CMAKE_CURRENT_SOURCE_DIR}/prebuilt")
set(PMD_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../fltk-pmd.git" CACHE PATH "pmd 源码目录（本地开发用）")

if (EXISTS "${PMD_PREBUILT}/lib/pmd.lib")
  # --- prebuilt 静态包
  add_executable(mdpad
    src/main.cpp
    src/AppWindow.cpp
    src/EditorPane.cpp
    src/FindBar.cpp
    src/Sidebar.cpp
    src/StatusBar.cpp
    src/TabBar.cpp
    src/DocFile.cpp
    src/AppTheme.cpp
    src/Preview.cpp
    src/FileAssoc.cpp
  )
  target_include_directories(mdpad PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${PMD_PREBUILT}/include")
  target_link_libraries(mdpad PRIVATE
    "${PMD_PREBUILT}/lib/pmd.lib"
    "${PMD_PREBUILT}/lib/fltk_ime.lib"
    "${PMD_PREBUILT}/lib/astyle.lib"
    "${PMD_PREBUILT}/lib/md4c.lib"
    "${PMD_PREBUILT}/lib/fltk_images.lib"
    "${PMD_PREBUILT}/lib/fltk_jpeg.lib"
    "${PMD_PREBUILT}/lib/fltk_png.lib"
    "${PMD_PREBUILT}/lib/fltk_z.lib"
    "${PMD_PREBUILT}/lib/fltk.lib")
else()
  # --- 源码路径（本地开发）：只编控件本体，不编它的自检/演示程序
  if (NOT EXISTS "${PMD_SRC_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "找不到 prebuilt 静态包，也找不到 pmd 源码：${PMD_SRC_DIR}（用 -DPMD_SRC_DIR=... 指定）")
  endif()
  set(PMD_BUILD_DEMO OFF CACHE BOOL "" FORCE)
  add_subdirectory("${PMD_SRC_DIR}" "${CMAKE_BINARY_DIR}/pmd")

  find_package(FLTK REQUIRED CONFIG)
  # FLTKConfig 里 FLTK_LIBRARIES 是裸库名，补一条搜索路径，免得链接器找不到 .lib
  link_directories("${FLTK_INCLUDE_DIRS}/../lib")

  add_executable(mdpad
    src/main.cpp
    src/AppWindow.cpp
    src/EditorPane.cpp
    src/FindBar.cpp
    src/Sidebar.cpp
    src/StatusBar.cpp
    src/TabBar.cpp
    src/DocFile.cpp
    src/AppTheme.cpp
    src/Preview.cpp
    src/FileAssoc.cpp
  )
  target_include_directories(mdpad PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(mdpad PRIVATE pmd ${FLTK_LIBRARIES})
endif()

# --- Windows 资源：图标 + 版本信息
# 版本号仍然只在 project(VERSION) 里写一次，这里把它摊成 rc 需要的两种形式。
if (WIN32)
  set(MDPAD_ICON_ID 101)
  set(MDPAD_VERSION_CSV
      "${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0")
  # rc.exe 会把路径里的反斜杠当转义序列，所以用正斜杠
  set(MDPAD_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/src/mdpad.ico")
  configure_file("${CMAKE_CURRENT_SOURCE_DIR}/src/mdpad.rc.in"
                 "${CMAKE_CURRENT_BINARY_DIR}/mdpad.rc" @ONLY)
  target_sources(mdpad PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/mdpad.rc")
  # 代码里创建窗口图标时用同一个 ID
  target_compile_definitions(mdpad PRIVATE MDPAD_ICON_ID=${MDPAD_ICON_ID})
endif()

if (WIN32)
  # 静态链接 FLTK 时这些系统库要自己带上（FLTKConfig 只给 FLTK 自己的 .lib）
  target_link_libraries(mdpad PRIVATE comctl32 ole32 oleaut32 uuid ws2_32 gdi32 user32
                                     shell32 advapi32 comdlg32 gdiplus winspool)
endif()

if (WIN32)
  # 按 GUI 程序链接：双击不弹黑框。要看日志就用 `--console` 启动（见 main.cpp）。
  set_target_properties(mdpad PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

# --- 打包
# FLTK 的静态库是按 /MD 编的，整程序没法编成 /MT 单文件。退一步用微软官方的
# app-local 部署：exe 旁边放 VC 运行时 DLL。UCRT（api-ms-win-crt-*）是 Win10
# 起的系统组件，不用带。
install(TARGETS mdpad RUNTIME DESTINATION ".")
set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ".")
include(InstallRequiredSystemLibraries)
if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
  install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/README.md" DESTINATION ".")
endif()

set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_NAME "mdpad")
set(CPACK_PACKAGE_VENDOR "pyle")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "mdpad-${PROJECT_VERSION}-win64")
include(CPack)
