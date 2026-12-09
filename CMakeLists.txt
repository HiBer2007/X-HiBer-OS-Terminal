# -----------------------------------------------------------------------------
# X-HiBer-OS-Terminal
#
# 终端（L1）与 Shell（L2）组件：全部按需编译——没用到的 profile、stdio
# 接管、Shell、第三方集成都不会进构建。
#
# 缓存变量：
#   XH_TERM_LIB_TYPE      STATIC | OBJECT（默认 STATIC）
#   XH_TERM_PROFILES      要编译的 TTL 协议 profile 列表（默认 xterm）
#                         可选：xterm ansi vt wyse —— 多个用分号分隔
#   XH_TERM_ENABLE_STDIO  是否编入 stdio / iostream 接管（默认 OFF）
#   XH_TERM_ENABLE_SHELL  是否编入 Shell（默认 OFF）
#
# 用法：
#   add_subdirectory(submodules/X-HiBer-OS-Terminal)
#   target_link_libraries(app PRIVATE xhiber_term)
# -----------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.20)

project(X-HiBer-OS-Terminal VERSION 0.1.0 LANGUAGES C CXX)

set(XH_TERM_LIB_TYPE "STATIC" CACHE STRING "xhiber_term library type: STATIC or OBJECT")
set_property(CACHE XH_TERM_LIB_TYPE PROPERTY STRINGS STATIC OBJECT)

set(XH_TERM_PROFILES "xterm" CACHE STRING
    "TTL profiles to compile: xterm;ansi;vt;wyse")
set(XH_TERM_ENABLE_STDIO OFF CACHE BOOL "Compile stdio / iostream takeover")
set(XH_TERM_ENABLE_SHELL OFF CACHE BOOL "Compile the Shell component")
set(XH_TERM_NEWLIB_WCHAR_STUBS ON CACHE BOOL
    "Provide weak stubs for getwc/putwc/ungetwc/swprintf (required by newlib-nano
     when libstdc++ iostreams are linked; harmless on full libc)")

if(NOT XH_TERM_LIB_TYPE MATCHES "^(STATIC|OBJECT)$")
    message(FATAL_ERROR "X-HiBer-OS-Terminal: XH_TERM_LIB_TYPE must be STATIC or OBJECT")
endif()

# ---- 基础源 + 选中的 profile ------------------------------------------------
set(_term_sources
    ${CMAKE_CURRENT_SOURCE_DIR}/src/module/xh_term.cpp
)

set(_known_profiles xterm ansi vt wyse)
set(_chosen_profiles "")
foreach(_p IN LISTS XH_TERM_PROFILES)
    if(NOT _p IN_LIST _known_profiles)
        message(FATAL_ERROR
            "X-HiBer-OS-Terminal: unknown profile '${_p}' (known: ${_known_profiles})")
    endif()
    list(APPEND _chosen_profiles ${_p})
    list(APPEND _term_sources
        ${CMAKE_CURRENT_SOURCE_DIR}/src/profiles/xh_term_profile_${_p}.cpp)
endforeach()
if(_chosen_profiles STREQUAL "")
    message(FATAL_ERROR "X-HiBer-OS-Terminal: XH_TERM_PROFILES must list at least one profile")
endif()

add_library(xhiber_term ${XH_TERM_LIB_TYPE} ${_term_sources})
add_library(XH::term ALIAS xhiber_term)

target_include_directories(xhiber_term PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

set_target_properties(xhiber_term PROPERTIES
    C_STANDARD 23
    C_STANDARD_REQUIRED ON
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE OFF
)

target_compile_definitions(xhiber_term PUBLIC
    XH_TERM_VERSION_STRING_VALUE="${PROJECT_VERSION}"
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(xhiber_term PRIVATE -Wall -Wextra)
endif()

if(XH_TERM_NEWLIB_WCHAR_STUBS)
    target_sources(xhiber_term PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/bsp/xh_term_newlib_wchar.cpp)
    target_compile_definitions(xhiber_term PUBLIC XH_TERM_NEWLIB_WCHAR_STUBS=1)
    # 链接顺序：本库排在 libstdc++ 之前处理，而 putwc/getwc/ungetwc/swprintf 的
    # 未定义引用来自后面的 libstdc++（与 libc 的 strftime），单遍扫描不会回溯，
    # 归档成员因此不被抽取。用 -u 把这些符号提前标为未定义，强制抽取。
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_link_options(xhiber_term INTERFACE
            -Wl,-u,putwc -Wl,-u,getwc -Wl,-u,ungetwc -Wl,-u,swprintf)
    endif()
endif()

# ---- 按需可选组件 -----------------------------------------------------------
if(XH_TERM_ENABLE_STDIO)
    target_sources(xhiber_term PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/module/xh_term_stdio.cpp)
    target_compile_definitions(xhiber_term PUBLIC XH_TERM_ENABLE_STDIO=1)
    message(STATUS "X-HiBer-OS-Terminal: stdio/iostream takeover ENABLED")
endif()

if(XH_TERM_ENABLE_SHELL)
    target_sources(xhiber_term PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/module/xh_shell.cpp)
    target_compile_definitions(xhiber_term PUBLIC XH_TERM_ENABLE_SHELL=1)
    message(STATUS "X-HiBer-OS-Terminal: Shell ENABLED")
endif()

# ---- 依赖 -------------------------------------------------------------------
if(TARGET xhiber_os)
    target_link_libraries(xhiber_term PUBLIC xhiber_os)
endif()
if(TARGET xhiber_uart)
    target_link_libraries(xhiber_term PUBLIC xhiber_uart)
endif()
if(TARGET stm32cubemx)
    target_link_libraries(xhiber_term PRIVATE stm32cubemx)
endif()

# ---- 集成层：目标在才编译（SWDVars / Telemetry 的命令与传输适配器） ---------
if(XH_TERM_ENABLE_SHELL AND TARGET xhiber_swdvars)
    target_sources(xhiber_term PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/integration/xh_shell_swd.cpp)
    target_compile_definitions(xhiber_term PUBLIC XH_TERM_HAS_SWD=1)
    message(STATUS "X-HiBer-OS-Terminal: SWDVars integration enabled")
endif()
if(XH_TERM_ENABLE_SHELL AND TARGET xhiber_telemetry)
    target_sources(xhiber_term PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/integration/xh_shell_telemetry.cpp)
    target_compile_definitions(xhiber_term PUBLIC XH_TERM_HAS_TELEMETRY=1)
    message(STATUS "X-HiBer-OS-Terminal: Telemetry integration enabled")
endif()

message(STATUS "X-HiBer-OS-Terminal: type=${XH_TERM_LIB_TYPE} profiles=${_chosen_profiles}")
