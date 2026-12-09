/**
 * @file    xh_term_profile_xterm.cpp
 * @brief   Unix / X11（xterm）profile —— 默认协议。
 *
 * 能力：8 色 SGR + 属性（粗体/下划线/反显）、CSI 定位与清行、
 *       1049 备用屏幕（alt screen，管理 TUI 用）、光标显隐。
 *
 * 组帧约定：所有 EmitXxx 返回 0 表示缓冲不足（调用方放弃该控制）；
 * 拼接失败立即返回 0，绝不越界。
 */
#include "xh_term.h"
#include "profile_fmt.h"

#include <cstring>

namespace {

/** 追加字面量；失败返回 0。 */
uint32_t Cat(uint8_t *buf, uint32_t cap, uint32_t used, const char *s, uint32_t len)
{
  if ((used + len) > cap) {
    return 0u;
  }
  std::memcpy(buf + used, s, len);
  return used + len;
}

/** 追加十进制数；失败返回 0。 */
uint32_t CatDec(uint8_t *buf, uint32_t cap, uint32_t used, uint32_t v)
{
  if (used >= cap) {
    return 0u;
  }
  const uint32_t n = XH_TermU32ToDec(v, buf + used, cap - used);
  return (n == 0u) ? 0u : (used + n);
}

uint32_t EmitReset(uint8_t *buf, uint32_t cap)
{
  return Cat(buf, cap, 0u, "\x1b[0m", 4u);
}

uint32_t EmitClear(uint8_t *buf, uint32_t cap)
{
  return Cat(buf, cap, 0u, "\x1b[2J", 4u);
}

uint32_t EmitHome(uint8_t *buf, uint32_t cap)
{
  return Cat(buf, cap, 0u, "\x1b[H", 3u);
}

uint32_t EmitMove(uint8_t *buf, uint32_t cap, uint8_t row, uint8_t col)
{
  uint32_t u = Cat(buf, cap, 0u, "\x1b[", 2u);
  u = CatDec(buf, cap, u, row);
  u = Cat(buf, cap, u, ";", 1u);
  u = CatDec(buf, cap, u, col);
  return Cat(buf, cap, u, "H", 1u);
}

/* SGR：DEFAULT → 39/49（还原前景/背景），其余 30+fg / 40+bg。 */
uint32_t EmitColor(uint8_t *buf, uint32_t cap, XH_TERM_Color fg, XH_TERM_Color bg)
{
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
    case XH_TERM_CLEAR_TO_END:
    default:
      return Cat(buf, cap, 0u, "\x1b[K", 3u);
  }
}

uint32_t EmitAltScreen(uint8_t *buf, uint32_t cap, bool on)
{
  return on ? Cat(buf, cap, 0u, "\x1b[?1049h", 8u) : Cat(buf, cap, 0u, "\x1b[?1049l", 8u);
}

uint32_t EmitCursor(uint8_t *buf, uint32_t cap, bool show)
{
  return show ? Cat(buf, cap, 0u, "\x1b[?25h", 6u) : Cat(buf, cap, 0u, "\x1b[?25l", 6u);
}

}  // namespace

extern "C" const XH_TERM_ProfileOps XH_TERM_Profile_xterm = {
    "xterm",
    EmitReset,
    EmitClear,
    EmitHome,
    EmitMove,
    EmitColor,
    EmitAttr,
    EmitClearLine,
    EmitAltScreen,
    EmitCursor,
};
