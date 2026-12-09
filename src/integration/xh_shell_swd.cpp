/**
 * @file    xh_shell_swd.cpp
 * @brief   Shell × X-HiBer-Driver-SWDVars 集成：`swd` 命令族。
 *
 * 仅在目标 xhiber_swdvars 存在且 XH_TERM_ENABLE_SHELL=ON 时编译。
 *
 * 命令：
 *   swd list            列出已注册变量（名/类型/地址/可写）
 *   swd get <name>      读一个变量（数组打印首元素与个数）
 *   swd set <name> <v>  写回（仅 XH_SWD_FLAG_WRITABLE 允许）
 */
#include "xh_shell.hpp"

#include "xh_swd.h"

#include <cstdlib>
#include <cstring>

namespace XH {
namespace SHELL {
inline namespace v1 {

namespace {

/** 把浮点按 3 位小数写进 buf（避免引入 iostream 浮点格式化，省 flash）。 */
void F32ToStr(float v, char *buf, uint32_t cap)
{
  uint32_t o = 0u;
  if (v < 0.0f) {
    if (o + 1u < cap) {
      buf[o++] = '-';
    }
    v = -v;
  }
  uint32_t ip = static_cast<uint32_t>(v);
  uint32_t fp = static_cast<uint32_t>((v - static_cast<float>(ip)) * 1000.0f + 0.5f);
  if (fp >= 1000u) {
    fp -= 1000u;
    ip++;
  }
  char tmp[12];
  uint32_t n = 0u;
  do {
    tmp[n++] = static_cast<char>('0' + (ip % 10u));
    ip /= 10u;
  } while ((ip != 0u) && (n < sizeof(tmp)));
  while ((n > 0u) && (o + 1u < cap)) {
    buf[o++] = tmp[--n];
  }
  if (o + 1u < cap) {
    buf[o++] = '.';
  }
  for (uint32_t div = 100u; (div >= 1u) && (o + 1u < cap); div /= 10u) {
    buf[o++] = static_cast<char>('0' + ((fp / div) % 10u));
    if (div == 1u) {
      break;
    }
  }
  if (o < cap) {
    buf[o] = '\0';
  } else {
    buf[cap - 1u] = '\0';
  }
}

const char *TypeName(uint8_t t)
{
  switch (t) {
    case XH_SWD_TYPE_F32:
      return "f32";
    case XH_SWD_TYPE_I32:
      return "i32";
    case XH_SWD_TYPE_U32:
      return "u32";
    case XH_SWD_TYPE_I16:
      return "i16";
    case XH_SWD_TYPE_U16:
      return "u16";
    case XH_SWD_TYPE_U8:
      return "u8";
    case XH_SWD_TYPE_I8:
      return "i8";
    default:
      return "?";
  }
}

/** 读一个条目并打印。 */
void PrintEntry(std::ostream &o, const xh_swd_entry_t &e)
{
  char buf[24];
  const volatile void *addr = e.addr;
  o << e.name << "  " << TypeName(e.type);
  if (e.count > 1u) {
    o << "[" << static_cast<int>(e.count) << "]";
  }
  o << "  @0x";
  /* 地址用十六进制手工输出（省 printf） */
  const uintptr_t a = reinterpret_cast<uintptr_t>(addr);
  for (int shift = 28; shift >= 0; shift -= 4) {
    const uint32_t nib = (static_cast<uint32_t>(a) >> shift) & 0xFu;
    buf[0] = (nib < 10u) ? static_cast<char>('0' + nib) : static_cast<char>('a' + nib - 10u);
    buf[1] = '\0';
    o << buf;
  }
  o << "  = ";
  switch (e.type) {
    case XH_SWD_TYPE_F32: {
      char fb[24];
      F32ToStr(*static_cast<const volatile float *>(addr), fb, sizeof(fb));
      o << fb;
      break;
    }
    case XH_SWD_TYPE_U32: {
      char ub[12];
      uint32_t v = *static_cast<const volatile uint32_t *>(addr);
      uint32_t n = 0u;
      do {
        ub[n++] = static_cast<char>('0' + (v % 10u));
        v /= 10u;
      } while ((v != 0u) && (n < sizeof(ub)));
      while (n > 0u) {
        const char c = ub[--n];
        o << c;
      }
      break;
    }
    case XH_SWD_TYPE_I32: {
      const int32_t v = *static_cast<const volatile int32_t *>(addr);
      if (v < 0) {
        o << "-";
        char ub[12];
        uint32_t u = static_cast<uint32_t>(-v);
        uint32_t n = 0u;
        do {
          ub[n++] = static_cast<char>('0' + (u % 10u));
          u /= 10u;
        } while ((u != 0u) && (n < sizeof(ub)));
        while (n > 0u) {
          const char c = ub[--n];
          o << c;
        }
      } else {
        char ub[12];
        uint32_t u = static_cast<uint32_t>(v);
        uint32_t n = 0u;
        do {
          ub[n++] = static_cast<char>('0' + (u % 10u));
          u /= 10u;
        } while ((u != 0u) && (n < sizeof(ub)));
        while (n > 0u) {
          const char c = ub[--n];
          o << c;
        }
      }
      break;
    }
    default: {
      const uint32_t v = *static_cast<const volatile uint8_t *>(addr);
      o << static_cast<int>(v);
      break;
    }
  }
  if ((e.flags & XH_SWD_FLAG_WRITABLE) != 0u) {
    o << "  [rw]";
  }
  o << "\r\n";
}

const xh_swd_entry_t *FindEntry(const char *name)
{
  const volatile xh_swd_table_t &t = g_xh_swd_table;
  const uint16_t n = t.count;
  for (uint16_t i = 0u; i < n; ++i) {
    if (std::strcmp(const_cast<const char *>(t.entries[i].name), name) == 0) {
      return const_cast<const xh_swd_entry_t *>(&t.entries[i]);
    }
  }
  return nullptr;
}

int CmdSwd(Shell &sh, int argc, char *const *argv)
{
  std::ostream &o = sh.out();
  const volatile xh_swd_table_t &t = g_xh_swd_table;

  if ((argc < 2) || (std::strcmp(argv[1], "list") == 0)) {
    o << "swd entries: " << static_cast<int>(t.count) << " / "
      << static_cast<int>(XH_SWD_MAX_ENTRIES) << "\r\n";
    for (uint16_t i = 0u; i < t.count; ++i) {
      PrintEntry(o, *const_cast<const xh_swd_entry_t *>(&t.entries[i]));
    }
    return 0;
  }
  if ((argc >= 3) && (std::strcmp(argv[1], "get") == 0)) {
    const xh_swd_entry_t *e = FindEntry(argv[2]);
    if (e == nullptr) {
      o << "no such entry: " << argv[2] << "\r\n";
      return 1;
    }
    PrintEntry(o, *e);
    return 0;
  }
  if ((argc >= 4) && (std::strcmp(argv[1], "set") == 0)) {
    const xh_swd_entry_t *e = FindEntry(argv[2]);
    if (e == nullptr) {
      o << "no such entry: " << argv[2] << "\r\n";
      return 1;
    }
    if ((e->flags & XH_SWD_FLAG_WRITABLE) == 0u) {
      o << "entry is read-only: " << argv[2] << "\r\n";
      return 1;
    }
    const float v = static_cast<float>(std::atof(argv[3]));
    switch (e->type) {
      case XH_SWD_TYPE_F32:
        *static_cast<volatile float *>(const_cast<void *>(e->addr)) = v;
        break;
      case XH_SWD_TYPE_U32:
        *static_cast<volatile uint32_t *>(const_cast<void *>(e->addr)) =
            static_cast<uint32_t>(std::atof(argv[3]));
        break;
      case XH_SWD_TYPE_I32:
        *static_cast<volatile int32_t *>(const_cast<void *>(e->addr)) =
            static_cast<int32_t>(std::atof(argv[3]));
        break;
      default:
        o << "unsupported type for set\r\n";
        return 1;
    }
    o << "ok: " << argv[2] << " = " << argv[3] << "\r\n";
    return 0;
  }
  o << "usage: swd list | swd get <name> | swd set <name> <value>\r\n";
  return 1;
}

}  // namespace

/** @brief 把 swd 命令族注册到管理器（由 ShellManager::Attach 在集成开关下调用）。 */
void RegisterSwdCommands(ShellManager &mgr)
{
  (void)mgr.Register(Command{"swd", "SWD variable registry (list/get/set)", CmdSwd});
}

}  // namespace v1
}  // namespace SHELL
}  // namespace XH
