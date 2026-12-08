#include "ed2k_calc.h"
#include <rhash.h>
#include <stdint.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <pthread.h>
#endif

#define CINEDECK_MD4_DIGEST_LEN 16U

/*
 * rhash_library_init() 只负责初始化算法的静态数据，非线程安全且无返回值，
 * 因此使用一次性初始化保证多线程下只执行一次。
 */
#if defined(_WIN32)
static INIT_ONCE g_rhash_init_once = INIT_ONCE_STATIC_INIT;

/**
 * @brief InitOnce 回调：初始化 rhash 静态数据。
 */
static BOOL CALLBACK rhash_init_callback(PINIT_ONCE once, PVOID param, PVOID *context)
{
    (void)once;
    (void)param;
    (void)context;
    rhash_library_init();
    return TRUE;
}

/**
 * @brief 确保 rhash 静态数据已初始化（线程安全）。
 */
static void ensure_rhash_initialized(void)
{
    InitOnceExecuteOnce(&g_rhash_init_once, rhash_init_callback, NULL, NULL);
}
#else
static pthread_once_t g_rhash_init_once = PTHREAD_ONCE_INIT;

/**
 * @brief pthread_once 回调：初始化 rhash 静态数据。
 */
static void rhash_init_callback(void)
{
    rhash_library_init();
}

/**
 * @brief 确保 rhash 静态数据已初始化（线程安全）。
 */
static void ensure_rhash_initialized(void)
{
    pthread_once(&g_rhash_init_once, rhash_init_callback);
}
#endif

/**
 * @brief 计算单段字节缓冲区 [0..len) 的 MD4 摘要（16 字节）。
 *
 * - 当 len == 0 时，data 允许为 NULL（空输入）。
 * - out_digest 必须指向至少 16 字节的可写内存。
 *
 * @param data 一个不可变的指向数据起始地址的指针
 * @param len 需要读取的数据长度
 * @param out_digest 存放每一段计算结果的数组
 *
 * @return 0 表示成功；非 0 表示参数无效或底层计算失败。
 */
int cinedeck_md4_digest(
    const uint8_t *data,
    size_t len,
    uint8_t out_digest[16])
{
    // 1. 判断传入参数是否合法
    if (!out_digest)
    {
        // 结果数组不存在
        return CINEDECK_MD4_ERR_NULL_OUT;
    }

    if (!data && len > 0)
    {
        // 数据长度存在，但是指向数据的指针不存在
        return CINEDECK_MD4_ERR_NULL_DATA;
    }

    // 2. 初始化rhash
    ensure_rhash_initialized();
    rhash ctx = rhash_init(RHASH_MD4);

    if (!ctx)
    {
        // rhash初始化失败
        return CINEDECK_MD4_ERR_RHASH_INIT;
    }

    // 3. 尝试进行MD4计算
    if (len > 0)
    {
        if (rhash_update(ctx, data, len) < 0)
        {
            rhash_free(ctx);
            // MD4计算失败
            return CINEDECK_MD4_ERR_RHASH_UPDATE;
        }
    }

    // 4. 结果刷入结果集合中
    if (rhash_final(ctx, out_digest) < 0)
    {
        rhash_free(ctx);
        // 保存当前块的MD4计算结果失败
        return CINEDECK_MD4_ERR_RHASH_FINAL;
    }

    // 5. 回收资源并且返回最终方法执行成功的标志0
    rhash_free(ctx);
    return CINEDECK_MD4_OK;
}

/**
 * @brief 根据各分块的 MD4 摘要列表计算最终 ED2K 哈希（16 字节）。
 *
 * - chunk_digests_concat 为连续存放的 chunk_count * 16 字节数据。
 * - chunk_count == 1 时直接拷贝该分块的 16 字节摘要；
 *   chunk_count > 1 时将所有分块摘要按顺序拼接后再计算一次 MD4。
 * - out_digest 必须指向至少 16 字节的可写内存。
 *
 * @param chunk_digests_concat 连续存放各分块 16 字节 MD4 的只读指针
 * @param chunk_count 分块数量（必须 > 0）
 * @param out_digest 存放最终 16 字节 ED2K 哈希的输出缓冲区
 *
 * @return 0 表示成功；非 0 表示参数无效或底层计算失败。
 */
int cinedeck_ed2k_hash_from_chunk_digests(
    const uint8_t *chunk_digests_concat,
    size_t chunk_count,
    uint8_t out_digest[16])
{
    // 1. 判断传入的数据是否合法
    if (!chunk_digests_concat || !out_digest || chunk_count == 0)
    {
        // 传入的参数不合法
        return CINEDECK_ED2K_ERR_INVALID_ARG;
    }

    // 溢出保护：chunk_count * 16 必须能用 size_t 表示
    if (chunk_count > SIZE_MAX / CINEDECK_MD4_DIGEST_LEN)
    {
        return CINEDECK_ED2K_ERR_INVALID_ARG;
    }

    // 2. 需要计算的内容只有一块
    if (chunk_count == 1)
    {
        memcpy(out_digest, chunk_digests_concat, CINEDECK_MD4_DIGEST_LEN);
        return CINEDECK_ED2K_OK;
    }

    // 3. 需要计算的内容有多块
    // 3.1 初始化rhash
    ensure_rhash_initialized();
    rhash ctx = rhash_init(RHASH_MD4);
    if (!ctx)
    {
        // rhash初始化失败
        return CINEDECK_ED2K_ERR_RHASH_INIT;
    }

    // 3.2 所有分块摘要本身是连续内存，直接一次 update，避免逐块调用开销
    size_t total_digest_bytes = chunk_count * CINEDECK_MD4_DIGEST_LEN;
    if (rhash_update(ctx, chunk_digests_concat, total_digest_bytes) < 0)
    {
        rhash_free(ctx);
        // 计算失败
        return CINEDECK_ED2K_ERR_RHASH_UPDATE;
    }

    // 4. 刷入计算结果到结果集合中，并返回成功标志0
    if (rhash_final(ctx, out_digest) < 0)
    {
        rhash_free(ctx);
        // 刷入计算结果失败
        return CINEDECK_ED2K_ERR_RHASH_FINAL;
    }

    rhash_free(ctx);
    return CINEDECK_ED2K_OK;
}