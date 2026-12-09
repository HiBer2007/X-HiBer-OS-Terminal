/**
 * @file    xh_term_newlib_wchar.cpp
 * @brief   newlib-nano 缺失的宽字符 stdio 函数桩。
 *
 * 背景：链接 libstdc++ 的 iostream（std::cout/cerr/cin 被拉入时）会带入
 *       `__gnu_cxx::stdio_sync_filebuf<wchar_t>`（std::wcout/wcin 的实现），
 *       它引用 getwc/putwc/ungetwc/swprintf；而 newlib-**nano** 不含这些
 *       宽字符函数，于是链接失败：
 *         undefined reference to `putwc` / `getwc` / `ungetwc` / `swprintf`
 *
 * 处理：提供 **weak** 定义。全量 libc（非 nano）自带强符号时自动让位，
 *       只有 nano 缺符号时这些桩生效。本工程不使用宽字符流，桩不会被真正
 *       调用；若将来要用 wcout，需改用全量 newlib 而非这些桩。
 *
 * 可经 XH_TERM_NEWLIB_WCHAR_STUBS=OFF 关闭（当你确定工具链不缺符号时）。
 */
#include <cstdarg>
#include <cstddef>
#include <cwchar>

extern "C" {

#ifndef XH_TERM_NEWLIB_WCHAR_STUBS

/* 不编入桩（工具链自带宽字符支持） */

#else

__attribute__((weak)) wint_t putwc(wchar_t wc, FILE *stream)
{
  (void)stream; /* 宽字符输出不支持：毫发无损地吞掉 */
  return static_cast<wint_t>(wc);
}

__attribute__((weak)) wint_t getwc(FILE *stream)
{
  (void)stream;
  return WEOF; /* 无宽字符输入源 */
}

__attribute__((weak)) wint_t ungetwc(wint_t wc, FILE *stream)
{
  (void)stream;
  return wc; /* 无缓冲可回退，原样返回 */
}

__attribute__((weak)) int swprintf(wchar_t *s, size_t n, const wchar_t *fmt, ...)
{
  (void)fmt;
  if ((s != nullptr) && (n > 0u)) {
    s[0] = L'\0';
  }
  return -1; /* 不支持：调用方（仅 locale 路径）不会走到这里 */
}

#endif /* XH_TERM_NEWLIB_WCHAR_STUBS */

}  // extern "C"
