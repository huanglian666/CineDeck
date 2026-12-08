cmake_minimum_required(VERSION 3.20)
project(cinedeck_c_core C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# ============================================================================
# 1. ED2K 静态库（依赖 vcpkg 提供的 rhash）
# ============================================================================
add_library(ed2k_calc STATIC
    src/ed2k_calc.c
)

target_include_directories(ed2k_calc
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# 兼容 vcpkg 依赖：优先通过 CMAKE_TOOLCHAIN_FILE / CMAKE_PREFIX_PATH 定位 rhash，
# 并回退到仓库根目录 vcpkg_installed/<triplet>
# （传 toolchain 时跟随实际 triplet；本地未传 toolchain 时为 arm64-osx）
set(_VCPKG_FALLBACK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../vcpkg_installed")
if(VCPKG_TARGET_TRIPLET)
    set(_DEFAULT_VCPKG_PREFIX "${_VCPKG_FALLBACK_ROOT}/${VCPKG_TARGET_TRIPLET}")
else()
    set(_DEFAULT_VCPKG_PREFIX "${_VCPKG_FALLBACK_ROOT}/arm64-osx")
endif()

# rhash 头文件目录（供 #include <rhash.h> 使用）
find_path(RHASH_INCLUDE_DIR
    NAMES rhash.h
    HINTS "${_DEFAULT_VCPKG_PREFIX}/include"
)

# rhash 静态库
find_library(RHASH_LIBRARY
    NAMES rhash
    HINTS "${_DEFAULT_VCPKG_PREFIX}/lib" "${CMAKE_PREFIX_PATH}/lib"
)

if(RHASH_INCLUDE_DIR)
    target_include_directories(ed2k_calc PRIVATE "${RHASH_INCLUDE_DIR}")
endif()
if(RHASH_LIBRARY)
    target_link_libraries(ed2k_calc PRIVATE "${RHASH_LIBRARY}")
endif()

if(MSVC)
    target_compile_options(ed2k_calc PRIVATE /W4 /utf-8)
else()
    target_compile_options(ed2k_calc PRIVATE -Wall -Wextra -O2)
endif()

# ============================================================================
# 2. MediaInfo 静态库
#
# 依赖仓库根目录 native_deps/ 下的官方发行包：
#   - macOS: native_deps/aarch64-apple-darwin/mediainfo/MediaInfoLib
#   - Windows: native_deps/x86_64-pc-windows-msvc/mediainfo/MediaInfo_DLL_*
# 若本地尚未放置对应平台依赖，则跳过该目标并给出告警，保证 ED2K 库仍可单独构建。
# ============================================================================
set(MEDIAINFO_INCLUDE_DIR "" CACHE PATH "MediaInfoDLL.h 所在目录（留空则自动探测 native_deps）")
set(MEDIAINFO_RUNTIME_LIB "" CACHE FILEPATH "MediaInfo 运行库路径（libmediainfo.0.dylib / MediaInfo.dll）")

if(NOT MEDIAINFO_INCLUDE_DIR OR NOT MEDIAINFO_RUNTIME_LIB)
    if(WIN32)
        set(_MI_NATIVE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../native_deps/x86_64-pc-windows-msvc/mediainfo")
        file(GLOB _MI_WIN_PKG "${_MI_NATIVE_DIR}/MediaInfo_DLL_*")
        if(_MI_WIN_PKG)
            list(GET _MI_WIN_PKG 0 _MI_WIN_PKG)
            set(_MI_INCLUDE_HINT "${_MI_WIN_PKG}/Developers/Source/MediaInfoDLL")
            set(_MI_RUNTIME_DIR "${_MI_WIN_PKG}")
            set(_MI_RUNTIME_NAME "MediaInfo.dll")
        endif()
    elseif(APPLE)
        set(_MI_NATIVE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../native_deps/aarch64-apple-darwin/mediainfo/MediaInfoLib")
        set(_MI_INCLUDE_HINT "${_MI_NATIVE_DIR}/Developpers/Include/MediaInfoDLL")
        set(_MI_RUNTIME_DIR "${_MI_NATIVE_DIR}")
        set(_MI_RUNTIME_NAME "libmediainfo.0.dylib")
    else()
        set(_MI_INCLUDE_HINT "")
    endif()

    # 注意：不能直接对 MEDIAINFO_INCLUDE_DIR / MEDIAINFO_RUNTIME_LIB 调 find_*，
    # 因为同名缓存变量一旦存在（即使为空）find_* 就不再搜索，改用临时变量探测。
    if(NOT MEDIAINFO_INCLUDE_DIR AND _MI_INCLUDE_HINT)
        find_path(_MI_INCLUDE_GUESS
            NAMES MediaInfoDLL.h
            HINTS "${_MI_INCLUDE_HINT}"
            NO_DEFAULT_PATH
        )
        if(_MI_INCLUDE_GUESS)
            set(MEDIAINFO_INCLUDE_DIR "${_MI_INCLUDE_GUESS}" CACHE PATH "MediaInfoDLL.h 所在目录" FORCE)
        endif()
    endif()

    if(NOT MEDIAINFO_RUNTIME_LIB AND _MI_RUNTIME_DIR)
        find_file(_MI_RUNTIME_GUESS
            NAMES "${_MI_RUNTIME_NAME}"
            HINTS "${_MI_RUNTIME_DIR}"
            NO_DEFAULT_PATH
        )
        if(_MI_RUNTIME_GUESS)
            set(MEDIAINFO_RUNTIME_LIB "${_MI_RUNTIME_GUESS}" CACHE FILEPATH "MediaInfo 运行库路径" FORCE)
        endif()
    endif()
endif()

if(MEDIAINFO_INCLUDE_DIR)
    add_library(mediainfo_export STATIC
        src/mediainfo_export.c
    )

    target_include_directories(mediainfo_export
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/include
        PRIVATE
            "${MEDIAINFO_INCLUDE_DIR}"
    )

    # MediaInfoDLL.h 通过 UNICODE 宏选择宽字符（wchar_t）接口：
    #   Windows 走 MediaInfo_* 宽字符导出，macOS 走 libmediainfo 的宽字符符号。
    target_compile_definitions(mediainfo_export PRIVATE UNICODE _UNICODE)

    if(MSVC)
        target_compile_options(mediainfo_export PRIVATE /W4 /utf-8)
    else()
        # MediaInfoDLL.h 内含大量 static 绑定函数，按第三方头文件处理，关闭 unused-function 告警；
        # 其 macOS 分支把 NULL 作为 CFIndex 传入，需关闭 Clang 21 默认报错的 int-conversion。
        target_compile_options(mediainfo_export PRIVATE -Wall -Wextra -O2
            -Wno-unused-function -Wno-int-conversion)
    endif()

    if(APPLE)
        # MediaInfoDLL.h 在 macOS 上使用 CoreFoundation 的 CFBundle API 定位 dylib
        target_link_libraries(mediainfo_export PRIVATE "-framework CoreFoundation")
    endif()

    if(NOT MEDIAINFO_RUNTIME_LIB)
        message(WARNING "未找到 MediaInfo 运行库（libmediainfo.0.dylib / MediaInfo.dll），运行测试前需手动放入可执行文件同目录。")
    endif()
else()
    message(WARNING "未找到 MediaInfoDLL.h，跳过 mediainfo_export 目标。可通过 -DMEDIAINFO_INCLUDE_DIR=... 指定。")
endif()

# ============================================================================
# 3. 测试程序
# ============================================================================
option(CINEDECK_BUILD_TESTS "Build C unit and file tests" OFF)
if(CINEDECK_BUILD_TESTS)
    # --- ED2K 单元测试 + 真实文件分块测试 ---
    add_executable(test_ed2k test_ed2k.c)
    target_link_libraries(test_ed2k PRIVATE ed2k_calc)
    if(RHASH_LIBRARY)
        target_link_libraries(test_ed2k PRIVATE "${RHASH_LIBRARY}")
    endif()

    # --- MediaInfo 导出测试 ---
    if(TARGET mediainfo_export)
        add_executable(test_mediainfo test_mediainfo.c)
        target_link_libraries(test_mediainfo PRIVATE mediainfo_export)

        # MediaInfoDLL.h 在运行时 dlopen/LoadLibrary，需把运行库放到可执行文件同目录
        if(MEDIAINFO_RUNTIME_LIB)
            add_custom_command(TARGET test_mediainfo POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${MEDIAINFO_RUNTIME_LIB}"
                        "$<TARGET_FILE_DIR:test_mediainfo>"
                COMMENT "复制 MediaInfo 运行库到测试程序目录"
            )
        endif()
    endif()
endif()
