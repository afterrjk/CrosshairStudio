# CMake 配置文件 - 屏幕准心软件

cmake_minimum_required(VERSION 3.10)
project(Crosshair VERSION 1.0.0 LANGUAGES CXX)

# 设置 C++ 标准
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Windows 特定设置
if(WIN32)
    # 设置为 Windows GUI 应用程序（不显示控制台）
    set(CMAKE_WIN32_EXECUTABLE ON)
endif()

# 图标先从 logo.ico 的实际解码像素重新生成，避免直接嵌入不一致的 ICO 帧。
add_executable(icon_builder EXCLUDE_FROM_ALL icon_builder.cpp)
target_link_libraries(icon_builder gdiplus)
set(GENERATED_APP_ICON ${CMAKE_CURRENT_SOURCE_DIR}/.generated_app_icon.ico)
add_custom_command(
    OUTPUT ${GENERATED_APP_ICON}
    COMMAND icon_builder ${CMAKE_CURRENT_SOURCE_DIR}/logo.ico ${GENERATED_APP_ICON}
    DEPENDS icon_builder icon_builder.cpp logo.ico
    VERBATIM
)
add_custom_target(app_icon ALL DEPENDS ${GENERATED_APP_ICON})

# 主程序逻辑与 UI 外壳分离，便于继续扩展面板和主题。
add_executable(crosshair WIN32 crosshair.cpp ui_shell.cpp tray_menu.cpp image_analysis.cpp preset_store.cpp color_palette.cpp crosshair.rc)
add_dependencies(crosshair app_icon)
set_source_files_properties(crosshair.rc PROPERTIES OBJECT_DEPENDS ${GENERATED_APP_ICON})

# 链接 Windows 库
if(WIN32)
    target_link_libraries(crosshair
        gdiplus
        msimg32
        shell32
        user32
        gdi32
        comctl32
        comdlg32
        winmm
        dwmapi
        shlwapi
    )
endif()

if(MINGW)
    target_link_options(icon_builder PRIVATE -municode)
    target_link_options(icon_builder PRIVATE -static -static-libgcc -static-libstdc++)
    target_compile_options(crosshair PRIVATE -O2 -ffunction-sections -fdata-sections)
    target_link_options(crosshair PRIVATE -static -static-libgcc -static-libstdc++ -Wl,--gc-sections)
endif()

# 设置输出目录
set_target_properties(crosshair PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)

# 安装规则
install(TARGETS crosshair DESTINATION bin)

# 提示信息
message(STATUS "===================================")
message(STATUS "屏幕准心软件 - C++ 版本")
message(STATUS "===================================")
message(STATUS "C++ 标准: C++${CMAKE_CXX_STANDARD}")
message(STATUS "编译器: ${CMAKE_CXX_COMPILER_ID}")
message(STATUS "系统: ${CMAKE_SYSTEM_NAME}")
message(STATUS "===================================")
