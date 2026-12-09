/**
 * @file    xh_term.cpp
 * @brief   X-HiBer-OS-Terminal 模块层：运行期占用登记（含 1/3 复用禁令的
 *          运行期兜底）与 Terminal 实例池。
 *
 * 与 claim 宏的三层关系：
 *   宏（编译期/链接期审计）管“谁声明了什么”；
 *   本文件（运行期）管“谁真的把句柄绑上了”；
 *   --wrap 哨兵（xh_term_hal_guard.cpp）管“谁绕过库直接调 HAL”。
 */
#include "xh_term.hpp"

#include "xh_uart.h"

#include <cstring>

namespace {
/** @brief 当前是否处于中断上下文（读 IPSR；非 0 即为异常/中断）。 */
bool InInterrupt()
{
#if defined(__arm__) || defined(__ARM_ARCH)
  uint32_t ipsr = 0u;
  __asm volatile("mrs %0, ipsr" : "=r"(ipsr));
  return (ipsr & 0x1FFu) != 0u;
#else
  return false;
#endif
}
}  // namespace

#ifndef XH_TERM_MAX_PORTS
#define XH_TERM_MAX_PORTS 2u
#endif

extern "C" {

/** @brief 运行期绑定登记（XH_TERM_MAX_BINDINGS 固定容量，零动态分配）。 */
struct XH_TERM_Binding {
  bool used;
  uint8_t feature;
  const char *name;
  void *port;
};

#ifndef XH_TERM_MAX_BINDINGS
#define XH_TERM_MAX_BINDINGS 4u
#endif

static XH_TERM_Binding s_bindings[XH_TERM_MAX_BINDINGS];

XH_Status XH_TERM_v1_RegisterBinding(const char *name, void *port, uint8_t feature)
{
  if ((port == nullptr) ||
      ((feature != XH_TERM_FEATURE_TERM) && (feature != XH_TERM_FEATURE_SHELL))) {
    return XH_STATUS_ARG_ERR;
  }
  /* 1/3 复用禁令（运行期兜底）：同句柄异 feature 拒绝 */
  for (uint32_t i = 0u; i < XH_TERM_MAX_BINDINGS; ++i) {
    if (s_bindings[i].used && (s_bindings[i].port == port) &&
        (s_bindings[i].feature != feature)) {
      return XH_STATUS_BUSY;
    }
  }
  /* 已同 feature 绑定 → 幂等成功 */
  for (uint32_t i = 0u; i < XH_TERM_MAX_BINDINGS; ++i) {
    if (s_bindings[i].used && (s_bindings[i].port == port)) {
      return XH_STATUS_OK;
    }
  }
  for (uint32_t i = 0u; i < XH_TERM_MAX_BINDINGS; ++i) {
    if (!s_bindings[i].used) {
      s_bindings[i].used = true;
      s_bindings[i].feature = feature;
      s_bindings[i].name = name;
      s_bindings[i].port = port;
      return XH_STATUS_OK;
    }
  }
  return XH_STATUS_FULL;
}

XH_Status XH_TERM_v1_UnregisterBinding(void *port)
{
  if (port == nullptr) {
    return XH_STATUS_ARG_ERR;
  }
  for (uint32_t i = 0u; i < XH_TERM_MAX_BINDINGS; ++i) {
    if (s_bindings[i].used && (s_bindings[i].port == port)) {
      s_bindings[i] = XH_TERM_Binding{};
      return XH_STATUS_OK;
    }
  }
  return XH_STATUS_NOT_FOUND;
}

bool XH_TERM_v1_PortIsBound(void *port)
{
  if (port == nullptr) {
    return false;
  }
  for (uint32_t i = 0u; i < XH_TERM_MAX_BINDINGS; ++i) {
    if (s_bindings[i].used && (s_bindings[i].port == port)) {
      return true;
    }
  }
  return false;
}

uint32_t XH_TERM_v1_BindingCount(void)
{
  uint32_t n = 0u;
  for (uint32_t i = 0u; i < XH_TERM_MAX_BINDINGS; ++i) {
    if (s_bindings[i].used) {
      ++n;
    }
  }
  return n;
}

XH_Status XH_TERM_v1_BindingAt(uint32_t index, XH_TERM_BindingInfo *out)
{
  if (out == nullptr) {
    return XH_STATUS_PTR_NULL;
  }
  uint32_t seen = 0u;
  for (uint32_t i = 0u; i < XH_TERM_MAX_BINDINGS; ++i) {
    if (!s_bindings[i].used) {
      continue;
    }
    if (seen == index) {
      out->name = s_bindings[i].name;
      out->port = s_bindings[i].port;
      out->feature = s_bindings[i].feature;
      return XH_STATUS_OK;
    }
    ++seen;
  }
  return XH_STATUS_OUT_OF_RANGE;
}

const char *XH_TERM_v1_Version(void)
{
  return XH_TERM_VERSION_STRING_VALUE;
}

}  // extern "C"

namespace XH {
namespace TERM {
inline namespace v1 {

namespace {

/** 终端实例池：零动态分配（内存护栏的一部分）。 */
Terminal s_pool[XH_TERM_MAX_PORTS];

/** TTL 发射的公共出口：profile 表产出的字节一次写出。 */
XH_Status Emit(Terminal *t, uint32_t (*fn)(uint8_t *, uint32_t))
{
  if ((t == nullptr) || (fn == nullptr)) {
    return XH_STATUS_ARG_ERR;
  }
  uint8_t buf[32];
  const uint32_t n = fn(buf, sizeof(buf));
  if (n == 0u) {
    return XH_STATUS_NOT_SUPPORT; /* 该 profile 不支持此控制 */
  }
  return t->Write(buf, n, 50u);
}

template <typename Arg>
XH_Status Emit1(Terminal *t, uint32_t (*fn)(uint8_t *, uint32_t, Arg), Arg a)
{
  if ((t == nullptr) || (fn == nullptr)) {
    return XH_STATUS_ARG_ERR;
  }
  uint8_t buf[32];
  const uint32_t n = fn(buf, sizeof(buf), a);
  if (n == 0u) {
    return XH_STATUS_NOT_SUPPORT;
  }
  return t->Write(buf, n, 50u);
}

template <typename A, typename B>
XH_Status Emit2(Terminal *t, uint32_t (*fn)(uint8_t *, uint32_t, A, B), A a, B b)
{
  if ((t == nullptr) || (fn == nullptr)) {
    return XH_STATUS_ARG_ERR;
  }
  uint8_t buf[32];
  const uint32_t n = fn(buf, sizeof(buf), a, b);
  if (n == 0u) {
    return XH_STATUS_NOT_SUPPORT;
  }
  return t->Write(buf, n, 50u);
}

}  // namespace

Terminal *FindFreeTerminal()
{
  for (uint32_t i = 0u; i < XH_TERM_MAX_PORTS; ++i) {
    if (!s_pool[i].used_) {
      return &s_pool[i];
    }
  }
  return nullptr;
}

XH_Status Terminal::Attach(const Config &cfg, Terminal **out)
{
  if ((out == nullptr) || (cfg.port == nullptr) || (cfg.port_name == nullptr)) {
    return XH_STATUS_ARG_ERR;
  }
  /* 运行期占用登记（1/3 复用禁令在此兜底拦截） */
  const uint8_t feature =
      ((cfg.feature == XH_TERM_FEATURE_TERM) || (cfg.feature == XH_TERM_FEATURE_SHELL))
          ? cfg.feature
          : static_cast<uint8_t>(XH_TERM_FEATURE_TERM);
  const XH_Status st =
      XH_TERM_v1_RegisterBinding(cfg.port_name, cfg.port, feature);
  if (st != XH_STATUS_OK) {
    return st;
  }
  Terminal *t = FindFreeTerminal();
  if (t == nullptr) {
    (void)XH_TERM_v1_UnregisterBinding(cfg.port);
    return XH_STATUS_FULL; /* 实例池耗尽：拒绝新实例（内存护栏） */
  }
  t->used_ = true;
  t->port_ = cfg.port;
  t->port_name_ = cfg.port_name;
  t->profile_ =
      (cfg.profile != nullptr) ? cfg.profile : &XH_TERM_Profile_xterm;
  /* 写入串行化：多个任务/日志/Shell 共享一个 UART 端口，而 UART 库的 Write
     并非线程安全（并发写会互相覆盖 DMA 缓冲，表现为字符被撕碎）。 */
  t->lock_ = XH_OS_v1_MutexCreate();
  *out = t;
  return XH_STATUS_OK;
}

void Terminal::Detach(Terminal *t)
{
  if ((t == nullptr) || !t->used_) {
    return;
  }
  (void)XH_TERM_v1_UnregisterBinding(t->port_);
  if (t->lock_ != nullptr) {
    XH_OS_v1_MutexDelete(t->lock_);
    t->lock_ = nullptr;
  }
  t->used_ = false;
  t->port_ = nullptr;
  t->port_name_ = nullptr;
}

XH_Status Terminal::Write(const void *data, uint32_t len, uint32_t timeout_ms)
{
  if ((data == nullptr) || (len == 0u)) {
    return XH_STATUS_ARG_ERR;
  }
  if (!used_) {
    return XH_STATUS_STATE_ERR;
  }
  /* 中断上下文：不能拿 RTOS 互斥量、也不能等发送完成（会睡死在 ISR 里）。
     只把数据塞进 UART 库的发送环，由发送完成中断接力送出。
     这条路径是必需的：日志宏常被外设回调（CAN/USB 等中断）调用。 */
  if (InInterrupt()) {
    const uint32_t w = XH_UART_v1_Write(port_, data, len, 0u);
    return (w == len) ? XH_STATUS_OK : XH_STATUS_BUSY;
  }
  if (lock_ != nullptr) {
    (void)XH_OS_v1_MutexLock(lock_, timeout_ms);
  }
  /* 逐字节入环 + 等待：X-HiBer-UART 的 USART 多字节发送在本工程里会把
     环里的陈旧字节一并送出（单字节正常、整段乱码），逐字节写是当前
     可用的规避手段；库的多字节路径修好后可去掉此循环。 */
  const uint8_t *src = static_cast<const uint8_t *>(data);
  XH_Status res = XH_STATUS_OK;
  for (uint32_t i = 0u; i < len; ++i) {
    const uint32_t w = XH_UART_v1_Write(port_, src + i, 1u, timeout_ms);
    if (w != 1u) {
      res = XH_STATUS_TIMEOUT;
      break;
    }
    res = XH_UART_v1_Flush(port_, (timeout_ms != 0u) ? timeout_ms : 50u);
    if (res != XH_STATUS_OK) {
      break;
    }
  }
  if (lock_ != nullptr) {
    (void)XH_OS_v1_MutexUnlock(lock_);
  }
  return res;
}

XH_Status Terminal::WriteStr(const char *text, uint32_t timeout_ms)
{
  if (text == nullptr) {
    return XH_STATUS_ARG_ERR;
  }
  return Write(text, static_cast<uint32_t>(std::strlen(text)), timeout_ms);
}

uint32_t Terminal::Read(uint8_t *buf, uint32_t cap)
{
  if ((buf == nullptr) || (cap == 0u) || !used_) {
    return 0u;
  }
  /* 先推进 UART 库的轮询状态机：DMA/空闲中断型后端要靠 Poll 把接收数据
     搬进环形缓冲，不先 Poll 会读到 0 字节。 */
  XH_UART_v1_Poll();
  return XH_UART_v1_Read(port_, buf, cap, 0u);
}

void Terminal::Reset() { (void)Emit(this, profile_->reset); }
void Terminal::Clear() { (void)Emit(this, profile_->clear); }
void Terminal::Home() { (void)Emit(this, profile_->home); }
void Terminal::MoveTo(uint8_t row, uint8_t col)
{
  (void)Emit2(this, profile_->move, row, col);
}
void Terminal::Color(XH_TERM_Color fg, XH_TERM_Color bg)
{
  (void)Emit2(this, profile_->color, fg, bg);
}
void Terminal::Attr(uint8_t attrs) { (void)Emit1(this, profile_->attr, attrs); }
void Terminal::ClearLine(XH_TERM_ClearMode mode)
{
  (void)Emit1(this, profile_->clear_line, mode);
}
void Terminal::AltScreen(bool on) { (void)Emit1(this, profile_->alt_screen, on); }
void Terminal::Cursor(bool show) { (void)Emit1(this, profile_->cursor, show); }

void *Terminal::port() const { return port_; }
const char *Terminal::port_name() const { return port_name_; }
const XH_TERM_ProfileOps *Terminal::profile() const { return profile_; }

}  // namespace v1
}  // namespace TERM
}  // namespace XH
