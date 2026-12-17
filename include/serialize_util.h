#ifndef SERIALIZE_UTIL_H
#define SERIALIZE_UTIL_H

#include <stddef.h>

/**
 * @brief 手机号脱敏：11位国内手机号格式化为 xxx****xxxx
 * @param out       输出缓冲区
 * @param out_len   输出缓冲区总长度
 * @param raw_phone 原始手机号字符串
 * @note  非11位字符串原样拷贝，空指针返回空串
 */
void serialize_mask_phone(char *out, size_t out_len, const char *raw_phone);

#endif

