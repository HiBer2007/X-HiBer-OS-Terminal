/**
 * @file    xh_term_profile_wyse.cpp
 * @brief   Wyse 系列 profile（WY-60 公共子集）。
 *
 * 与 ANSI/DEC 的差别：
 *   - 光标定位用 **CSI row ; col H** 在 WY 上可用，但清屏是 **ESC + 'Y'**
 *     一类的厂商私有序列（WY-60 用 CSI 2J 亦被多数兼容终端接受）；
 *   - 文字属性使用 WY 的 SGR 数值（与 ANSI 相同区间）；
 *   - 备用屏幕/光标显隐不提供（返回 0）。
 *
 * 实现策略：采用**最保守的公共交叉集**——凡是 WY-50/60 手册与 ANSI 兼容
 * 终端都接受的序列才发；不确定的一律返回 0 让调用方降级。
 */
#include "xh_term.h"

#include <cstring>

namespace {

uint32_t Cat(uint8_t *buf, uint32_t cap, uint32_t used, const char *s, uint32_t len)
{
  if ((used + len) > cap) {
    return 0u;
  }
  std::memcpy(buf + used, s, len);
  return used + len;
}

uint32_t CatDec(uint8_t *buf, uint32_t cap, uint32_t used, uint32_t v)
{
  if (used >= cap) {
    return 0u;
  }
  uint8_t tmp[10];
  uint32_t n = 0u;
  do {
    tmp[n++] = static_cast<uint8_t>('0' + (v % 10u));
    v /= 10u;
  } while ((v != 0u) && (n < sizeof(tmp)));
  if ((used + n) > cap) {
    return 0u;
  }
  for (uint32_t i = 0u; i < n; ++i) {
    buf[used + i] = tmp[n - 1u - i];
  }
  return used + n;
}

uint32_t EmitReset(uint8_t *buf, uint32_t cap) { return Cat(buf, cap, 0u, "\x1b[0m", 4u); }
uint32_t EmitClear(uint8_t *buf, uint32_t cap) { return Cat(buf, cap, 0u, "\x1b[2J", 4u); }
uint32_t EmitHome(uint8_t *buf, uint32_t cap) { return Cat(buf, cap, 0u, "\x1b[1;1H", 6u); }

uint32_t EmitMove(uint8_t *buf, uint32_t cap, uint8_t row, uint8_t col)
{
  uint32_t u = Cat(buf, cap, 0u, "\x1b[", 2u);
  u = CatDec(buf, cap, u, row);
  u = Cat(buf, cap, u, ";", 1u);
  u = CatDec(buf, cap, u, col);
  return Cat(buf, cap, u, "H", 1u);
}

uint32_t EmitColor(uint8_t *buf, uint32_t cap, XH_TERM_Color fg, XH_TERM_Color bg)
{
  /* WY-60 支持 8 色 SGR */
  const uint32_t code_fg = (fg == XH_TERM_COLOR_DEFAULT) ? 39u : (29u + fg);
  const uint32_t code_bg = (bg == XH_TERM_COLOR_DEFAULT) ? 49u : (39u + bg);
  uint32_t u = Cat(buf, cap, 0u, "\x1b[", 2u);
  u = CatDec(buf, cap, u, code_fg);
  u = Cat(buf, cap, u, ";", 1u);
  u = CatDec(buf, cap, u, code_bg);
  return Cat(buf, cap, u, "m", 1u);
}

uint32_t EmitAttr(uint8_t *buf, uint32_t cap, uint8_t attrs)
{
  uint32_t u = Cat(buf, cap, 0u, "\x1b[", 2u);
  if (attrs == 0u) {
    return Cat(buf, cap, u, "0m", 2u);
  }
  bool first = true;
  const uint8_t codes[3] = {1u, 4u, 7u};
  for (uint32_t i = 0u; i < 3u; ++i) {
    if ((attrs & (1u << i)) == 0u) {
      continue;
    }
    if (!first) {
      u = Cat(buf, cap, u, ";", 1u);
    }
    u = CatDec(buf, cap, u, codes[i]);
    first = false;
  }
  return Cat(buf, cap, u, "m", 1u);
}

uint32_t EmitClearLine(uint8_t *buf, uint32_t cap, XH_TERM_ClearMode mode)
{
  switch (mode) {
    case XH_TERM_CLEAR_TO_START:
      return Cat(buf, cap, 0u, "\x1b[1K", 4u);
    case XH_TERM_CLEAR_WHOLE:
      return Cat(buf, cap, 0u, "\x1b[2K", 4u);
    default:
      return Cat(buf, cap, 0u, "\x1b[K", 3u);
  }
}

uint32_t EmitAltScreen(uint8_t *, uint32_t, bool) { return 0u; }
uint32_t EmitCursor(uint8_t *, uint32_t, bool) { return 0u; }

}  // namespace

extern "C" const XH_TERM_ProfileOps XH_TERM_Profile_wyse = {
    "wyse",   EmitReset, EmitClear, EmitHome, EmitMove,
    EmitColor, EmitAttr, EmitClearLine, EmitAltScreen, EmitCursor,
};
