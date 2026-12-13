cmake_minimum_required(VERSION 3.21)
project(KType LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt6 REQUIRED COMPONENTS Core Gui)

# 库里不带任何图片：底图与图片预设的 json 都放在发布包的 images/ 目录里，运行期读。
# 早先这几张图是用 resources/pictures.qrc 编进静态库的（exe 单独拷走也能跑），
# 现在改成“图跟图片预设同处一层”，exe 必须和 images/ 一起发。
add_library(KType STATIC
    KType.h
    src/Internal.h
    src/GifEncoder.cpp
    src/Palette.cpp
    src/Layout.cpp
    src/Bubble.cpp
    src/Type.cpp
    src/Public.cpp
)
target_link_libraries(KType PUBLIC Qt6::Core Qt6::Gui)
target_include_directories(KType PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(KType_demo examples/main.cpp)
target_link_libraries(KType_demo PRIVATE KType)

# 底图目录必须跟着 exe 走：demo 也复制一份，免得只能在仓库根运行
function(ktype_copy_images target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND}
                -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/images
                -DDST=$<TARGET_FILE_DIR:${target}>/images
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_presets.cmake
        COMMENT "复制底图目录到输出目录")
endfunction()
ktype_copy_images(KType_demo)

# 图形界面挑参数用的工具；没装 Widgets 的机器上直接跳过，不影响库本身
find_package(Qt6 QUIET COMPONENTS Widgets)
if (Qt6Widgets_FOUND)
    # 预设不进 exe：默认预设就是 presets/ 目录里的那几个 json，随发布包一起发。
    # 以前用 rcc 把 presets/*.json 编进来，少一个文件 rcc 就报 “Cannot find file” → MSB8066，
    # 整个 GUI 目录直接构不出来；现在改成运行期读文件，构建不再依赖它们。
    add_executable(KType_gui
        gui/main.cpp
        gui/GuiCommon.h
        gui/Widgets.h
        gui/Widgets.cpp
        gui/PreviewView.h
        gui/PresetIO.h
        gui/PresetIO.cpp
        gui/ImagePresetIO.h
        gui/ImagePresetIO.cpp
        gui/ImageGallery.h
        gui/ImageGallery.cpp
        gui/Config.h
        gui/Config.cpp
        gui/MainWindow.h
        gui/MainWindow.cpp
        gui/MainWindowImagePanel.cpp
        gui/MainWindowSidebar.cpp
        gui/MainWindowCommit.cpp
        gui/MainWindowHistory.cpp
        gui/MainWindowEvents.cpp
        gui/MainWindowPresets.cpp
        gui/MainWindowContentEdit.cpp
        gui/MainWindowPreview.cpp
        gui/MainWindowRules.cpp
        gui/SelfTest.cpp)
    target_link_libraries(KType_gui PRIVATE KType Qt6::Widgets)
    set_target_properties(KType_gui PROPERTIES WIN32_EXECUTABLE ON OUTPUT_NAME "KType")

    # 图标两处都要：exe 资源（资源管理器/任务栏用）+ Qt 资源（窗口图标用，QIcon 读 :/ktype.ico）。
    # .ico 是多尺寸的（16~256），Qt 的 ico 读取器会挑最合适的那一档。
    target_sources(KType_gui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/assets/ktype.rc")
    qt_add_resources(KType_gui "ktype_icon"
        PREFIX "/"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/ktype.ico")

    # 编完把 presets/ 摆到 exe 旁边：双击启动时 CWD 就是 exe 目录，正好读到这一份。
    # 发布时把 exe 和 presets/ 一起拷走即可，不需要额外脚本。
    # 走一个小脚本而不是直接 copy_directory：源目录不在时要跳过，不能让构建失败。
    add_custom_command(TARGET KType_gui POST_BUILD
        COMMAND ${CMAKE_COMMAND}
                -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/presets
                -DDST=$<TARGET_FILE_DIR:KType_gui>/presets
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/copy_presets.cmake
        COMMENT "复制预设到输出目录")
    # 图片预设（底图 + 排版区）跟底图 png 合并成一个 images/ 目录，扫描时靠 kind 区分 json
    ktype_copy_images(KType_gui)
    install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/presets
            DESTINATION ${CMAKE_INSTALL_BINDIR} OPTIONAL)
    install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/images
            DESTINATION ${CMAKE_INSTALL_BINDIR} OPTIONAL)
endif()

# 警告开关：两个目标共用一份。非 MSVC 也要有，否则 GCC/Clang 下等于裸编
set(KTYPE_WARNINGS)
if (MSVC)
    list(APPEND KTYPE_WARNINGS /utf-8 /W4)
else()
    list(APPEND KTYPE_WARNINGS -Wall -Wextra -Wpedantic)
endif()
target_compile_options(KType PRIVATE ${KTYPE_WARNINGS})
target_compile_options(KType_demo PRIVATE ${KTYPE_WARNINGS})
if (TARGET KType_gui)
    target_compile_options(KType_gui PRIVATE ${KTYPE_WARNINGS})
endif()