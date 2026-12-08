#ifndef CINEDECK_MEDIAINFO_EXPORT_H
#define CINEDECK_MEDIAINFO_EXPORT_H

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief cinedeck_mi_export_txt 返回码枚举
     *
     * 0 表示成功；负值表示对应阶段失败。
     */
    typedef enum cinedeck_mi_status
    {
        CINEDECK_MI_OK = 0,                /* 导出成功 */
        CINEDECK_MI_ERR_INVALID_ARG = -1,  /* video_path 或 out_txt_path 为空或空字符串 */
        CINEDECK_MI_ERR_MI_INIT = -2,      /* MediaInfo 实例创建或初始化失败 */
        CINEDECK_MI_ERR_OPEN_VIDEO = -3,   /* 打开或解析视频文件失败 */
        CINEDECK_MI_ERR_INFORM_EMPTY = -4, /* 获取 MediaInfo 文本报告为空或失败 */
        CINEDECK_MI_ERR_WRITE_FILE = -5    /* 打开或写入目标 mediainfo.txt 失败 */
    } cinedeck_mi_status_t;

    /**
     * @brief 读取视频文件并通过 MediaInfo 导出 UTF-8 编码的文本报告到指定路径。
     *
     * - 路径参数按 UTF-8 解释，不依赖进程 locale。
     * - 输出文件固定为 UTF-8（无 BOM），与系统代码页无关。
     * - 函数内部对 MediaInfo 动态库做一次性加载，可被多线程并发调用
     *   （每次调用使用独立句柄）。
     *
     * @param video_path   视频文件路径（UTF-8，'\0' 结尾，非空）
     * @param out_txt_path 目标 mediainfo.txt 文件路径（UTF-8，'\0' 结尾，非空）
     * @return 0 表示成功，负值对应 cinedeck_mi_status_t 中的错误码
     */
    int cinedeck_mi_export_txt(
        const char *video_path,
        const char *out_txt_path);

#ifdef __cplusplus
}
#endif
#endif