#include "serialize_util.h"
#include <string.h>
#include <stdio.h>


void serialize_mask_phone(char *out, size_t out_len, const char *raw_phone)
{
    if (!out || out_len == 0) return;

    size_t n = raw_phone ? strlen(raw_phone) : 0;
    /* 长度够才按"前 3 + **** + 后 4"脱敏；太短的（含空串）统一打码，
     * 避免像"只处理 11 位"那样把 13 位固话/带区号号码原样漏出去 */
    if (n >= 7)
        snprintf(out, out_len, "%.3s****%s", raw_phone, raw_phone + n - 4);
    else
        snprintf(out, out_len, "***");
}
