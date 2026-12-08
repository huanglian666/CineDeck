#include "mediainfo_export.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
 * @brief 校验入参非法的场景返回 CINEDECK_MI_ERR_INVALID_ARG。
 *
 * @return 0 表示全部通过；非 0 表示存在不符合预期的返回码。
 */
static int test_invalid_args(void)
{
    char out_path[256] = "mediainfo_test_output.txt";
    int rc = 0;

    rc = cinedeck_mi_export_txt(NULL, out_path);
    if (rc != CINEDECK_MI_ERR_INVALID_ARG)
    {
        fprintf(stderr, "[FAIL] video_path=NULL 返回 %d，期望 %d\n", rc, CINEDECK_MI_ERR_INVALID_ARG);
        return -1;
    }

    rc = cinedeck_mi_export_txt("", out_path);
    if (rc != CINEDECK_MI_ERR_INVALID_ARG)
    {
        fprintf(stderr, "[FAIL] video_path=\"\" 返回 %d，期望 %d\n", rc, CINEDECK_MI_ERR_INVALID_ARG);
        return -1;
    }

    rc = cinedeck_mi_export_txt("dummy.mkv", NULL);
    if (rc != CINEDECK_MI_ERR_INVALID_ARG)
    {
        fprintf(stderr, "[FAIL] out_txt_path=NULL 返回 %d，期望 %d\n", rc, CINEDECK_MI_ERR_INVALID_ARG);
        return -1;
    }

    rc = cinedeck_mi_export_txt("dummy.mkv", "");
    if (rc != CINEDECK_MI_ERR_INVALID_ARG)
    {
        fprintf(stderr, "[FAIL] out_txt_path=\"\" 返回 %d，期望 %d\n", rc, CINEDECK_MI_ERR_INVALID_ARG);
        return -1;
    }

    printf("[PASS] 参数校验：非法入参均返回 CINEDECK_MI_ERR_INVALID_ARG\n");
    return 0;
}

/**
 * @brief 打开导出结果文件，打印大小与开头内容，确认报告确实写入。
 *
 * @param path 待检查的 mediainfo 文本文件路径
 * @return 0 表示文件存在且非空；非 0 表示检查失败
 */
static int check_output_file(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp)
    {
        fprintf(stderr, "[FAIL] 无法打开输出文件 [%s]\n", path);
        return -1;
    }

    if (fseek(fp, 0, SEEK_END) != 0)
    {
        fprintf(stderr, "[FAIL] fseek 失败\n");
        fclose(fp);
        return -1;
    }

    long size = ftell(fp);
    rewind(fp);

    if (size <= 0)
    {
        fprintf(stderr, "[FAIL] 输出文件为空 [%s]\n", path);
        fclose(fp);
        return -1;
    }

    printf("[PASS] 输出文件: %s\n", path);
    printf("       文件大小: %ld 字节\n", size);
    printf("       ---- 报告开头 ----\n");

    char buf[401];
    size_t n = fread(buf, 1, sizeof(buf) - 1U, fp);
    buf[n] = '\0';
    printf("%s\n", buf);
    printf("       ---- 报告结尾 ----\n");

    fclose(fp);
    return 0;
}

/**
 * @brief 测试入口。
 *
 * 用法：
 *   ./test_mediainfo <video_path> [out_txt_path]
 *
 * 不传参数时只执行参数校验用例并给出用法提示。
 */
int main(int argc, char **argv)
{
    printf("=== MediaInfo 导出测试 ===\n");

    if (test_invalid_args() != 0)
    {
        return 1;
    }

    if (argc < 2)
    {
        printf("\n提示：传入视频文件路径可执行真实导出测试，例如：\n");
        printf("  %s /path/to/your/sample.mkv [out.txt]\n", argv[0]);
        return 0;
    }

    const char *video_path = argv[1];
    const char *out_path = (argc >= 3) ? argv[2] : "mediainfo_test_output.txt";

    printf("\n视频文件: %s\n", video_path);
    printf("输出文件: %s\n", out_path);

    int rc = cinedeck_mi_export_txt(video_path, out_path);
    if (rc != CINEDECK_MI_OK)
    {
        fprintf(stderr, "[FAIL] cinedeck_mi_export_txt 返回错误码 %d\n", rc);
        return 1;
    }

    if (check_output_file(out_path) != 0)
    {
        return 1;
    }

    printf("\n=== 全部测试通过 ===\n");
    return 0;
}
