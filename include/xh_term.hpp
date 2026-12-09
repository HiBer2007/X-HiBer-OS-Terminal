/**
 * @file    xh_term.hpp
 * @brief   X-HiBer-OS-Terminal 的权威接口（C++）：L1 终端引擎 + stdio 接管。
 *
 * Terminal 绑定一个 X-HiBer-UART 端口实例（Init 指定），提供：
 *   - TTL 控制发射（经所选 profile 表：清屏/定位/彩色/属性/alt-screen）；
 *   - 原始读写（写带超时；读非阻塞，供 Shell 泵用）；
 *   - stdio 接管（Stdio::Attach 一个函数同时拿下 _write/_read 与
 *     cout/cerr/cin 的 rdbuf——Detach 可还原）。
 *
 * 内存模型：固定实例池（XH_TERM_MAX_PORTS，默认 2），零动态分配。
 */
#ifndef XH_TERM_HPP
#define XH_TERM_HPP

#include "xh_term.h"
#include "xh_os.h"

namespace XH {
namespace TERM {
/** @brief 当前默认 API 版本；加 v2 时把 inline 换绑即可。 */
inline namespace v1 {

/** @brief 终端实例：一个 UART 端口一个对象，占用经 claim 层保护。 */
class Terminal {
 public:
  struct Config {
    void *port;                        /**< 必填：X-HiBer-UART 端口实例句柄 */
    const char *port_name;            /**< 必填：占用名（与 claim 宏一致） */
    const XH_TERM_ProfileOps *profile; /**< 协议 profile；nullptr = xterm */
    /**
     * @brief 本端口整栈的用途：只用终端 = TERM(1)；再叠 Shell = SHELL(3)。
     *
     * Shell 是架在 Terminal 之上的同一份占用，不是第二个占用者——
     * ShellManager::Attach 复用**同一 feature** 登记（幂等），因此不会触发
     * 1/3 互斥。真正的 1/3 复用（两个独立消费者抢同一个口）仍会被拒。
     */
    uint8_t feature;
  };

  /**
   * @brief 绑定端口。
   * @return XH_STATUS_OK；
   *         BUSY     —— 该句柄已被另一 feature（Terminal/Shell 互斥）占用；
   *         FULL     —— 实例池耗尽（内存护栏：不动态分配）；
   *         ARG_ERR  —— 端口句柄为空。
   */
  static XH_Status Attach(const Config &cfg, Terminal **out);
  static void Detach(Terminal *t);

  /* ---- 原始通道 ---- */
  XH_Status Write(const void *data, uint32_t len, uint32_t timeout_ms);
  XH_Status WriteStr(const char *text, uint32_t timeout_ms = 50u);
  /** @brief 非阻塞读：把端口当前可用字节取走，返回取到的字节数。 */
  uint32_t Read(uint8_t *buf, uint32_t cap);

  /* ---- TTL 控制（经 profile 表发射，一次 Write 刷出） ---- */
  void Reset();                                   /* 还原属性与颜色 */
  void Clear();                                   /* 清屏 */
  void Home();                                    /* 光标回原点 */
  void MoveTo(uint8_t row, uint8_t col);          /* 1 基行列定位 */
  void Color(XH_TERM_Color fg, XH_TERM_Color bg = XH_TERM_COLOR_DEFAULT);
  void Attr(uint8_t attrs);                       /* XH_TERM_ATTR_* 掩码；0=还原 */
  void ClearLine(XH_TERM_ClearMode mode);
  void AltScreen(bool on);                        /* profile 不支持则忽略 */
  void Cursor(bool show);                         /* profile 不支持则忽略 */

  /* ---- 查询 ---- */
  void *port() const;
  const char *port_name() const;
  const XH_TERM_ProfileOps *profile() const;

  /**
   * @brief 切换 TTL 协议 profile（运行期）。
   * @param ops 目标 profile；nullptr → 回落到 xterm
   * @note  只影响后续控制序列的编码；已输出的内容不会重绘。
   */
  void SetProfile(const XH_TERM_ProfileOps *ops);

  Terminal() = default;
  ~Terminal() = default;
  Terminal(const Terminal &) = delete;
  Terminal &operator=(const Terminal &) = delete;

 private:
  friend class TerminalPool;
  friend Terminal *FindFreeTerminal();
  bool used_ = false;
  void *port_ = nullptr;
  const char *port_name_ = nullptr;
  const XH_TERM_ProfileOps *profile_ = nullptr;
  /**
   * @brief 写互斥：X-HiBer-UART 的 Write 不是线程安全的（DMA 缓冲会互相覆盖），
   *        而日志、Shell、各任务都可能同时输出。所有写入经此串行化。
   */
  XH_OS_Mutex lock_ = nullptr;
};

/** @brief 取一个空闲终端实例（池内；池空返回 nullptr）。实现于模块层。 */
Terminal *FindFreeTerminal();

/** @brief stdio / iostream 接管（一个函数；再一个函数还原）。 */
class Stdio {
 public:
  /**
   * @brief 让 t 成为 STDIO 的宿主：
   *        1) strong _write/_read（覆盖工程 syscalls.c 的 weak 版）；
   *        2) cout/cerr 的 rdbuf 与 cin 的 rdbuf 换接到终端流缓冲。
   * @return BUSY —— 已有终端接管中（先 Detach）。
   * @note  本翻译单元仅在 XH_TERM_ENABLE_STDIO=ON 时编译链接。
   */
  static XH_Status Attach(Terminal &t);
  /** @brief 还原到接管前的 rdbuf（_write/_read 同时退回直通）。 */
  static void Detach();
  /** @brief 当前接管的终端（未接管返回 nullptr）。 */
  static Terminal *Current();
};

}  // namespace v1
}  // namespace TERM
}  // namespace XH

#endif /* XH_TERM_HPP */
