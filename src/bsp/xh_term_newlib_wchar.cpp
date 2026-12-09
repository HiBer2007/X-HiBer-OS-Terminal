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
 * 处理：提供**强**定义（注意：不能是 weak——链接器不会为了一个未定义引用去
 *       抽取静态库里只含 weak 定义的目标文件，weak 桩会被静默忽略，链接依旧
 *       报 undefined）。因此这里给强符号，并靠 CMake 选项
 *       XH_TERM_NEWLIB_WCHAR_STUBS 控制是否编入：newlib-nano 保持 ON；
 *       换成全量 newlib（自带实现）时置 OFF，避免重复定义。
 *
 * 本工程不使用宽字符流，桩不会被真正调用；若将来要用 wcout，应改用全量
 * newlib 而不是这些桩。
 *
 * 可经 XH_TERM_NEWLIB_WCHAR_STUBS=OFF 关闭。
 */
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cwchar>

extern "C" {

#ifndef XH_TERM_NEWLIB_WCHAR_STUBS

/* 不编入桩（工具链自带宽字符支持） */

#else

wint_t putwc(wchar_t wc, FILE *stream)
{
  (void)stream; /* 宽字符输出不支持：毫发无损地吞掉 */
  return static_cast<wint_t>(wc);
}

wint_t getwc(FILE *stream)
{
  (void)stream;
  return WEOF; /* 无宽字符输入源 */
}

wint_t ungetwc(wint_t wc, FILE *stream)
{
  (void)stream;
  return wc; /* 无缓冲可回退，原样返回 */
}

int swprintf(wchar_t *s, size_t n, const wchar_t *fmt, ...)
{
  (void)fmt;
  if ((s != nullptr) && (n > 0u)) {
    s[0] = L'\0';
  }
  return -1; /* 不支持：调用方（strftime 的宽字符路径）不会走到这里 */
}

#endif /* XH_TERM_NEWLIB_WCHAR_STUBS */

}  // extern "C"
