# 把 presets/ 摆到 exe 旁边（POST_BUILD 调用，参数 SRC / DST 由 CMakeLists 传进来）。
# 源目录不存在时只是跳过：预设是运行期文件，缺了它构建照样得成功，
# 不能像 rcc 那样一缺文件就把整个 GUI 目标卡死。
if(NOT EXISTS "${SRC}")
    message(STATUS "presets 目录不存在，跳过复制：${SRC}")
    return()
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_directory "${SRC}" "${DST}"
                RESULT_VARIABLE copy_result)
if(NOT copy_result EQUAL 0)
    message(WARNING "复制预设到 ${DST} 失败（${copy_result}），exe 照常可用")
endif()