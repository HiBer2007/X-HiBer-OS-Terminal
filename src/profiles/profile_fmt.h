/**
 * @file    profile_fmt.h
 * @brief   profile 实现共享的极小数值格式化（不引入 snprintf，省栈省 flash）。
 */
#ifndef XH_TERM_PROFILE_FMT_H
#define XH_TERM_PROFILE_FMT_H

#include <stdint.h>

/** @brief 无符号十进制写入 buf（不含结尾符），返回字节数；cap 不足返回 0。 */
static inline uint32_t XH_TermU32ToDec(uint32_t v, uint8_t *buf, uint32_t cap)
{
  uint8_t tmp[10];
  uint32_t n = 0u;
  do {
    tmp[n++] = static_cast<uint8_t>('0' + (v % 10u));
    v /= 10u;
  } while ((v != 0u) && (n < sizeof(tmp)));
  if (n > cap) {
    return 0u;
  }
  for (uint32_t i = 0u; i < n; ++i) {
    buf[i] = tmp[n - 1u - i];
  }
  return n;
}

/** @brief 追加字面量（s 长度已知），返回写入后总长；越界返回 0。 */
static inline uint32_t XH_TermAppend(uint8_t *buf, uint32_t cap, uint32_t used,
                                     const char *s, uint32_t len)
{
  if ((used + len) > cap) {
    return 0u;
  }
  for (uint32_t i = 0u; i < len; ++i) {
    buf[used + i] = static_cast<uint8_t>(s[i]);
  }
  return used + len;
}

#endif /* XH_TERM_PROFILE_FMT_H */
