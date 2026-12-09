/* 使用 POSIX 线程局部 locale（uselocale/newlocale），需在包含系统头文件前声明 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "mediainfo_export.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <locale.h>
#include <pthread.h>
#endif

#include <MediaInfoDLL.h>

/**
 * @brief 内部写入阶段返回码（仅用于函数间传递，对外统一映射为 cinedeck_mi_status_t）。
 */
typedef enum mi_internal_status
{
    MI_INTERNAL_OK = 0,         /* 写入成功 */
    MI_INTERNAL_ERR_ARG = 1,    /* 参数为空 */
    MI_INTERNAL_ERR_ENCODE = 2, /* UTF-8 编解码失败 */
    MI_INTERNAL_ERR_OPEN = 3,   /* 打开目标文件失败 */
    MI_INTERNAL_ERR_WRITE = 4   /* 写入或关闭文件失败 */
} mi_internal_status_t;

/* MediaInfo 动态库只需加载一次，使用一次性初始化保证多线程安全 */
static int g_mi_load_result = -1;

#if defined(_WIN32)
static INIT_ONCE g_mi_load_once = INIT_ONCE_STATIC_INIT;

/**
 * @brief InitOnce 回调：加载 MediaInfo.dll 并记录结果。
 */
static BOOL CALLBACK mi_load_callback(PINIT_ONCE once, PVOID param, PVOID *context)
{
    (void)once;
    (void)param;
    (void)context;
    g_mi_load_result = (int)MediaInfoDLL_Load();
    return TRUE;
}

/**
 * @brief 确保 MediaInfo 动态库已加载（线程安全）。
 *
 * @return 1 表示加载成功；其他值表示失败
 */
static int ensure_media_info_loaded(void)
{
    InitOnceExecuteOnce(&g_mi_load_once, mi_load_callback, NULL, NULL);
    return g_mi_load_result;
}
#else
static pthread_once_t g_mi_load_once = PTHREAD_ONCE_INIT;

/**
 * @brief pthread_once 回调：加载 libmediainfo 并记录结果。
 */
static void mi_load_callback(void)
{
    g_mi_load_result = (int)MediaInfoDLL_Load();
}

/**
 * @brief 确保 MediaInfo 动态库已加载（线程安全）。
 *
 * @return 1 表示加载成功；其他值表示失败
 */
static int ensure_media_info_loaded(void)
{
    pthread_once(&g_mi_load_once, mi_load_callback);
    return g_mi_load_result;
}
#endif

/**
 * @brief 进入 UTF-8 线程局部 locale，规避 MediaInfo 在 C locale 下无法转换中文路径/文本。
 *
 * - Windows：MediaInfo 使用 UTF-16 宽字符接口，不依赖 locale，直接返回 0。
 * - 类 Unix：通过 newlocale + uselocale 只影响当前线程，不影响进程全局 locale，
 *   也不会与宿主进程或其他线程产生竞态。
 *
 * @return 上一次的线程 locale；Windows 下固定返回 0
 */
#if defined(_WIN32)
typedef int mi_locale_scope_t;

static mi_locale_scope_t enter_utf8_locale(void)
{
    return 0;
}

static void leave_utf8_locale(mi_locale_scope_t previous)
{
    (void)previous;
}
#else
typedef locale_t mi_locale_scope_t;

static pthread_once_t g_utf8_locale_once = PTHREAD_ONCE_INIT;
static locale_t g_utf8_locale = (locale_t)0;

/**
 * @brief 一次性创建 UTF-8 locale，兼容不同 Unix 的 locale 命名。
 */
static void init_utf8_locale(void)
{
    static const char *const candidates[] = {"C.UTF-8", "en_US.UTF-8", "UTF-8"};
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i)
    {
        g_utf8_locale = newlocale(LC_ALL_MASK, candidates[i], (locale_t)0);
        if (g_utf8_locale != (locale_t)0)
        {
            break;
        }
    }
}

/**
 * @brief 切换当前线程到 UTF-8 locale。
 *
 * @return 切换前的线程 locale；若系统无可用 UTF-8 locale 则返回 0（保持原 locale）
 */
static mi_locale_scope_t enter_utf8_locale(void)
{
    pthread_once(&g_utf8_locale_once, init_utf8_locale);
    if (g_utf8_locale == (locale_t)0)
    {
        return (locale_t)0;
    }
    return uselocale(g_utf8_locale);
}

/**
 * @brief 恢复调用前的线程 locale。
 *
 * @param previous enter_utf8_locale 的返回值
 */
static void leave_utf8_locale(mi_locale_scope_t previous)
{
    if (g_utf8_locale != (locale_t)0)
    {
        uselocale(previous);
    }
}
#endif

/**
 * @brief 将 UTF-8 字符串转换为宽字符字符串，不依赖进程 locale。
 *
 * - Windows：使用 MultiByteToWideChar(CP_UTF8)，输出 UTF-16。
 * - 类 Unix：手工按 UTF-8 解码为 wchar_t（macOS/Linux 下为 UTF-32），并拒绝
 *   非法字节序列、过长编码、代理区码点和超出 U+10FFFF 的码点。
 *
 * @param utf8_str 以 '\0' 结尾的 UTF-8 字符串
 * @return 调用方需 free 的宽字符串；转换失败返回 NULL
 */
static wchar_t *utf8_to_wide(const char *utf8_str)
{
    if (!utf8_str)
    {
        return NULL;
    }

#if defined(_WIN32)
    int wide_len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8_str, -1, NULL, 0);
    if (wide_len <= 0)
    {
        return NULL;
    }

    wchar_t *wide_buf = (wchar_t *)malloc((size_t)wide_len * sizeof(wchar_t));
    if (!wide_buf)
    {
        return NULL;
    }

    if (MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS, utf8_str, -1, wide_buf, wide_len) <= 0)
    {
        free(wide_buf);
        return NULL;
    }
    return wide_buf;
#else
    size_t byte_len = strlen(utf8_str);
    /* 每个 UTF-8 码点至少占 1 字节，因此码点数不会超过字节数 */
    wchar_t *wide_buf = (wchar_t *)malloc((byte_len + 1U) * sizeof(wchar_t));
    if (!wide_buf)
    {
        return NULL;
    }

    size_t i = 0;
    size_t out_len = 0;
    while (i < byte_len)
    {
        unsigned char first = (unsigned char)utf8_str[i];
        uint32_t code_point = 0;
        size_t extra_bytes = 0;

        if (first < 0x80U)
        {
            code_point = first;
        }
        else if ((first & 0xE0U) == 0xC0U)
        {
            code_point = first & 0x1FU;
            extra_bytes = 1;
        }
        else if ((first & 0xF0U) == 0xE0U)
        {
            code_point = first & 0x0FU;
            extra_bytes = 2;
        }
        else if ((first & 0xF8U) == 0xF0U)
        {
            code_point = first & 0x07U;
            extra_bytes = 3;
        }
        else
        {
            free(wide_buf);
            return NULL;
        }

        if (i + extra_bytes >= byte_len)
        {
            free(wide_buf);
            return NULL;
        }

        for (size_t k = 1; k <= extra_bytes; ++k)
        {
            unsigned char next = (unsigned char)utf8_str[i + k];
            if ((next & 0xC0U) != 0x80U)
            {
                free(wide_buf);
                return NULL;
            }
            code_point = (code_point << 6) | (uint32_t)(next & 0x3FU);
        }

        /* 拒绝过长编码、UTF-16 代理区与非法码点 */
        if ((extra_bytes == 1 && code_point < 0x80U) ||
            (extra_bytes == 2 && code_point < 0x800U) ||
            (extra_bytes == 3 && code_point < 0x10000U) ||
            (code_point >= 0xD800U && code_point <= 0xDFFFU) ||
            code_point > 0x10FFFFU)
        {
            free(wide_buf);
            return NULL;
        }

        wide_buf[out_len++] = (wchar_t)code_point;
        i += extra_bytes + 1U;
    }

    wide_buf[out_len] = L'\0';
    return wide_buf;
#endif
}

/**
 * @brief 将宽字符报告转换为 UTF-8，不依赖进程 locale。
 *
 * @param wide_str 以 L'\0' 结尾的宽字符串
 * @param out_len  输出 UTF-8 字节数（不含结尾 '\0'），不可为 NULL
 * @return 调用方需 free 的 UTF-8 缓冲区；转换失败返回 NULL
 */
static char *wide_to_utf8(const wchar_t *wide_str, size_t *out_len)
{
    if (!wide_str || !out_len)
    {
        return NULL;
    }

#if defined(_WIN32)
    int utf8_len = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, wide_str, -1, NULL, 0, NULL, NULL);
    if (utf8_len <= 1)
    {
        return NULL;
    }

    char *utf8_buf = (char *)malloc((size_t)utf8_len);
    if (!utf8_buf)
    {
        return NULL;
    }

    int converted = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, wide_str, -1, utf8_buf, utf8_len, NULL, NULL);
    if (converted <= 1)
    {
        free(utf8_buf);
        return NULL;
    }

    *out_len = (size_t)(converted - 1);
    return utf8_buf;
#else
    size_t wide_len = wcslen(wide_str);
    size_t byte_len = 0;

    /* 第一遍：校验码点并计算 UTF-8 字节数 */
    for (size_t i = 0; i < wide_len; ++i)
    {
        uint32_t code_point = (uint32_t)wide_str[i];
        if (code_point > 0x10FFFFU ||
            (code_point >= 0xD800U && code_point <= 0xDFFFU))
        {
            return NULL;
        }

        if (code_point <= 0x7FU)
        {
            byte_len += 1U;
        }
        else if (code_point <= 0x7FFU)
        {
            byte_len += 2U;
        }
        else if (code_point <= 0xFFFFU)
        {
            byte_len += 3U;
        }
        else
        {
            byte_len += 4U;
        }
    }

    char *utf8_buf = (char *)malloc(byte_len + 1U);
    if (!utf8_buf)
    {
        return NULL;
    }

    /* 第二遍：编码为 UTF-8 */
    size_t pos = 0;
    for (size_t i = 0; i < wide_len; ++i)
    {
        uint32_t code_point = (uint32_t)wide_str[i];
        if (code_point <= 0x7FU)
        {
            utf8_buf[pos++] = (char)code_point;
        }
        else if (code_point <= 0x7FFU)
        {
            utf8_buf[pos++] = (char)(0xC0U | (code_point >> 6));
            utf8_buf[pos++] = (char)(0x80U | (code_point & 0x3FU));
        }
        else if (code_point <= 0xFFFFU)
        {
            utf8_buf[pos++] = (char)(0xE0U | (code_point >> 12));
            utf8_buf[pos++] = (char)(0x80U | ((code_point >> 6) & 0x3FU));
            utf8_buf[pos++] = (char)(0x80U | (code_point & 0x3FU));
        }
        else
        {
            utf8_buf[pos++] = (char)(0xF0U | (code_point >> 18));
            utf8_buf[pos++] = (char)(0x80U | ((code_point >> 12) & 0x3FU));
            utf8_buf[pos++] = (char)(0x80U | ((code_point >> 6) & 0x3FU));
            utf8_buf[pos++] = (char)(0x80U | (code_point & 0x3FU));
        }
    }

    utf8_buf[pos] = '\0';
    *out_len = pos;
    return utf8_buf;
#endif
}

/**
 * @brief 将宽字符报告以 UTF-8 写入目标 txt 文件。
 *
 * @param report_wide   MediaInfo 返回的宽字符报告（非空）
 * @param out_txt_path  目标文件路径（UTF-8，非空）
 * @return mi_internal_status_t 中的内部返回码
 */
static mi_internal_status_t write_report_to_file(
    const wchar_t *report_wide, const char *out_txt_path)
{
    if (!report_wide || report_wide[0] == L'\0' || !out_txt_path || out_txt_path[0] == '\0')
    {
        return MI_INTERNAL_ERR_ARG;
    }

    size_t utf8_len = 0;
    char *utf8_buf = wide_to_utf8(report_wide, &utf8_len);
    if (!utf8_buf)
    {
        return MI_INTERNAL_ERR_ENCODE;
    }

    FILE *fp = NULL;
#if defined(_WIN32)
    /* Windows 下 fopen 按 ANSI 代码页解释路径，中文路径会失败，必须用 _wfopen */
    wchar_t *wide_path = utf8_to_wide(out_txt_path);
    if (!wide_path)
    {
        free(utf8_buf);
        return MI_INTERNAL_ERR_OPEN;
    }
    fp = _wfopen(wide_path, L"wb");
    free(wide_path);
#else
    fp = fopen(out_txt_path, "wb");
#endif

    if (!fp)
    {
        free(utf8_buf);
        return MI_INTERNAL_ERR_OPEN;
    }

    size_t written = fwrite(utf8_buf, 1, utf8_len, fp);
    int close_rc = fclose(fp);
    free(utf8_buf);

    if (written != utf8_len || close_rc != 0)
    {
        return MI_INTERNAL_ERR_WRITE;
    }

    return MI_INTERNAL_OK;
}

/**
 * @brief 读取视频文件并通过 MediaInfo 导出文本报告到指定路径。
 *
 * @param video_path   视频文件路径（UTF-8，'\0' 结尾，非空）
 * @param out_txt_path 目标 mediainfo.txt 文件路径（UTF-8，'\0' 结尾，非空）
 * @return 0 表示成功，负值对应 cinedeck_mi_status_t 中的错误码
 */
int cinedeck_mi_export_txt(
    const char *video_path,
    const char *out_txt_path)
{
    /* 1. 入参校验 */
    if (!video_path || video_path[0] == '\0' || !out_txt_path || out_txt_path[0] == '\0')
    {
        return CINEDECK_MI_ERR_INVALID_ARG;
    }

    /* 2. 加载 MediaInfo 动态库（一次性初始化，多线程安全） */
    if (ensure_media_info_loaded() != 1)
    {
        return CINEDECK_MI_ERR_MI_INIT;
    }

    /* MediaInfo 的宽字符转换依赖 locale；整个调用期间切换到当前线程的 UTF-8 locale */
    mi_locale_scope_t locale_scope = enter_utf8_locale();

    cinedeck_mi_status_t status = CINEDECK_MI_OK;
    void *mi_handle = NULL;
    wchar_t *wide_video_path = NULL;
    const wchar_t *report = NULL;
    int opened = 0;

    /* 3. 初始化 MediaInfo 句柄 */
    mi_handle = MediaInfo_New();
    if (!mi_handle)
    {
        status = CINEDECK_MI_ERR_MI_INIT;
        goto done;
    }

    /* 设置纯文本输出模式；选项返回值仅做空指针保护，不因内容差异判定失败 */
    if (!MediaInfo_Option(mi_handle, L"Inform", L"") ||
        !MediaInfo_Option(mi_handle, L"Complete", L"1"))
    {
        status = CINEDECK_MI_ERR_MI_INIT;
        goto done;
    }

    /* 4. 转换视频路径并打开文件 */
    wide_video_path = utf8_to_wide(video_path);
    if (!wide_video_path)
    {
        status = CINEDECK_MI_ERR_OPEN_VIDEO;
        goto done;
    }

    opened = (MediaInfo_Open(mi_handle, wide_video_path) != 0);
    if (!opened)
    {
        status = CINEDECK_MI_ERR_OPEN_VIDEO;
        goto done;
    }

    /* 5. 获取文本报告 */
    report = MediaInfo_Inform(mi_handle, 0);
    if (!report || report[0] == L'\0')
    {
        status = CINEDECK_MI_ERR_INFORM_EMPTY;
        goto done;
    }

    /* 6. 写入目标 txt 文件 */
    if (write_report_to_file(report, out_txt_path) != MI_INTERNAL_OK)
    {
        status = CINEDECK_MI_ERR_WRITE_FILE;
        goto done;
    }

done:
    free(wide_video_path);
    if (mi_handle)
    {
        if (opened)
        {
            MediaInfo_Close(mi_handle);
        }
        MediaInfo_Delete(mi_handle);
    }
    leave_utf8_locale(locale_scope);

    return status;
}
