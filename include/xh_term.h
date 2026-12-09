/**
 * @file    xh_term.h
 * @brief   X-HiBer-OS-Terminal —— 终端与 Shell 组件的共享 C ABI：
 *          占用登记（1/3 复用禁令的运行期兜底）与 TTL 协议 profile 表。
 *
 * 分层：
 *   - 本文件是 L0/L1 的 C 可用层；
 *   - L1 终端与 L2 Shell 的权威接口在 xh_term.hpp（C++）；Shell 按需求
 *     不提供 C 层，只有 C++ 接口。
 *
 * 1/3 复用保护（requirements 第 4 条，已按确认收敛为只查复用）：
 *   ① 类型层（编译期）xh_term.hpp 的 PortToken<N> 特化：同 TU 重复声明
 *      → 编译器 redefinition 错误；
 *   ② 实体层（链接期）PortDeed<N> 唯一名凭据：跨 TU 同端口第二份定义
 *      → 链接器 multiple definition，构建终止；
 *   ③ 运行期兜底：XH_TERM_v1_RegisterBinding 对同端口异 feature 返回
 *      XH_STATUS_BUSY，Terminal::Attach / Shell::Create 原样上抛。
 */
#ifndef XH_TERM_H
#define XH_TERM_H

#include "xh_def.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------- */
/* 占用者编号                                                                */
/* ------------------------------------------------------------------------- */

/** @brief 占用者编号：与需求条目一一对应（1 = 终端接口，3 = Shell 接口）。 */
typedef enum XH_TERM_Feature : uint8_t {
  XH_TERM_FEATURE_TERM = 1u, /**< 需求 1：Terminal */
  XH_TERM_FEATURE_SHELL = 3u /**< 需求 3：Shell */
} XH_TERM_Feature;

/**
 * @brief 运行期登记端口绑定。
 *
 * @param name    端口占用名（如 "uart6"、"usb"）；NULL 表示只登记句柄
 * @param port    X-HiBer-UART 端口实例句柄
 * @param feature XH_TERM_FEATURE_*（其它值 → ARG_ERR）
 * @return XH_STATUS_OK
 *         XH_STATUS_BUSY      同句柄已被另一 feature 占用（1/3 复用禁令）
 *         XH_STATUS_FULL      登记表已满（XH_TERM_MAX_BINDINGS）
 *         XH_STATUS_ARG_ERR   参数非法
 * @note 同 feature 重复登记是幂等的。
 */
XH_Status XH_TERM_v1_RegisterBinding(const char *name, void *port, uint8_t feature);

/** @brief 解除绑定（句柄不存在时空操作）。 */
XH_Status XH_TERM_v1_UnregisterBinding(void *port);

/** @brief 句柄当前是否被 Terminal/Shell 之一占用。 */
bool XH_TERM_v1_PortIsBound(void *port);

/** @brief 已登记绑定数。 */
uint32_t XH_TERM_v1_BindingCount(void);

/** @brief 一条登记的只读快照（供 Shell 的 deeds 命令与调试打印）。 */
typedef struct XH_TERM_BindingInfo {
  const char *name; /**< 端口占用名 */
  void *port;       /**< UART 端口实例 */
  uint8_t feature;  /**< XH_TERM_FEATURE_* */
} XH_TERM_BindingInfo;

/**
 * @brief 按序号读一条登记（0..count-1）。
 * @return XH_STATUS_OK 或 XH_STATUS_OUT_OF_RANGE
 */
XH_Status XH_TERM_v1_BindingAt(uint32_t index, XH_TERM_BindingInfo *out);

/* ------------------------------------------------------------------------- */
/* TTL 协议 profile 表                                                       */
/* ------------------------------------------------------------------------- */

/** @brief 基本色（profile 内部映射到各自转义；DEFAULT 还原）。 */
typedef enum XH_TERM_Color : uint8_t {
  XH_TERM_COLOR_DEFAULT = 0,
  XH_TERM_COLOR_BLACK = 1,
  XH_TERM_COLOR_RED = 2,
  XH_TERM_COLOR_GREEN = 3,
  XH_TERM_COLOR_YELLOW = 4,
  XH_TERM_COLOR_BLUE = 5,
  XH_TERM_COLOR_MAGENTA = 6,
  XH_TERM_COLOR_CYAN = 7,
  XH_TERM_COLOR_WHITE = 8
} XH_TERM_Color;

/** @brief 属性位掩码（可叠加，0 = 还原）。 */
typedef enum XH_TERM_Attr : uint8_t {
  XH_TERM_ATTR_BOLD = 0x01u,
  XH_TERM_ATTR_UNDERLINE = 0x02u,
  XH_TERM_ATTR_REVERSE = 0x04u
} XH_TERM_Attr;

/** @brief 清行模式。 */
typedef enum XH_TERM_ClearMode : uint8_t {
  XH_TERM_CLEAR_TO_END = 0,
  XH_TERM_CLEAR_TO_START = 1,
  XH_TERM_CLEAR_WHOLE = 2
} XH_TERM_ClearMode;

/**
 * @brief 一个协议 profile 的转义发射表。
 *
 * 每个函数把序列写进 buf（不越过 cap），返回写入字节数；返回 0 表示
 * 缓冲不足或该协议不支持此控制（调用方据此放弃该控制）。
 * profile 源文件按 XH_TERM_PROFILES 选择编译，未选中的不进构建。
 */
typedef struct XH_TERM_ProfileOps {
  const char *name;
  uint32_t (*reset)(uint8_t *buf, uint32_t cap);                          /* 还原属性/色 */
  uint32_t (*clear)(uint8_t *buf, uint32_t cap);                          /* 清屏 */
  uint32_t (*home)(uint8_t *buf, uint32_t cap);                           /* 光标回原点 */
  uint32_t (*move)(uint8_t *buf, uint32_t cap, uint8_t row, uint8_t col); /* 1 基 */
  uint32_t (*color)(uint8_t *buf, uint32_t cap, XH_TERM_Color fg, XH_TERM_Color bg);
  uint32_t (*attr)(uint8_t *buf, uint32_t cap, uint8_t attrs);            /* 掩码 */
  uint32_t (*clear_line)(uint8_t *buf, uint32_t cap, XH_TERM_ClearMode mode);
  uint32_t (*alt_screen)(uint8_t *buf, uint32_t cap, bool on);            /* 不支持→0 */
  uint32_t (*cursor)(uint8_t *buf, uint32_t cap, bool show);              /* 不支持→0 */
} XH_TERM_ProfileOps;

/* 四个内置 profile（按 XH_TERM_PROFILES 选择性编译） */
extern const XH_TERM_ProfileOps XH_TERM_Profile_xterm; /* Unix/X11（默认） */
extern const XH_TERM_ProfileOps XH_TERM_Profile_ansi;
extern const XH_TERM_ProfileOps XH_TERM_Profile_vt;    /* DEC VT220 子集 */
extern const XH_TERM_ProfileOps XH_TERM_Profile_wyse;  /* WY-60 最小子集 */

/** @brief 版本字符串（CMake 注入，非 CMake 工程用兜底值）。 */
#ifndef XH_TERM_VERSION_STRING_VALUE
#define XH_TERM_VERSION_STRING_VALUE "0.1.0"
#endif

const char *XH_TERM_v1_Version(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* XH_TERM_H */
