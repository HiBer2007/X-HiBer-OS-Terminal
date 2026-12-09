/**
 * @file    xh_shell.hpp
 * @brief   X-HiBer-OS-Terminal 的 Shell 组件（C++ only，无 C 层）。
 *
 * 能力：
 *   - 多实例：一个物理终端上并存多个 Shell 实例（tmux/screen 风格），
 *     快捷键（默认 Ctrl+T）进入管理 TUI：n 新建 / x 关闭 / 数字切换 /
 *     ESC 返回；只有前台实例接收输入，后台实例输出进背板缓冲。
 *   - 标准 C++ 流：每实例持有 ShellOStream / ShellIStream，分别继承
 *     std::ostream / std::istream，命令内部可像操作 cout/cin 一样使用。
 *   - 命令注册与解析：Register(name, help, fn)；提示符、回显、退格、
 *     参数按空白切分（上限 XH_SHELL_ARGS_MAX）。
 *   - 缓冲与溢出：每实例输入环 XH_SHELL_INPUT_RING 字节、背板
 *     XH_SHELL_BACKLOG 字节；满则丢弃并计数（dropped），绝不阻塞泵。
 *   - 内存护栏：实例池固定 XH_SHELL_MAX_INSTANCES；池满时 Create 返回
 *     XH_STATUS_NO_MEM 并打印明确提示，不做任何动态分配。
 *
 * 依赖：X-HiBer-OS（临界区/毫秒节拍）、X-HiBer-UART（经 Terminal）。
 */
#ifndef XH_SHELL_HPP
#define XH_SHELL_HPP

#include "xh_term.hpp"

#include <istream>
#include <ostream>
#include <streambuf>

#ifndef XH_SHELL_MAX_INSTANCES
#define XH_SHELL_MAX_INSTANCES 8u
#endif
#ifndef XH_SHELL_LINE_MAX
#define XH_SHELL_LINE_MAX 128u
#endif
#ifndef XH_SHELL_ARGS_MAX
#define XH_SHELL_ARGS_MAX 8u
#endif
#ifndef XH_SHELL_INPUT_RING
#define XH_SHELL_INPUT_RING 64u
#endif
#ifndef XH_SHELL_BACKLOG
#define XH_SHELL_BACKLOG 128u
#endif
#ifndef XH_SHELL_MAX_COMMANDS
#define XH_SHELL_MAX_COMMANDS 32u
#endif
#ifndef XH_SHELL_NAME_MAX
#define XH_SHELL_NAME_MAX 12u
#endif
#ifndef XH_SHELL_HOTKEY
#define XH_SHELL_HOTKEY 0x14u /* Ctrl+T */
#endif

namespace XH {
namespace SHELL {
inline namespace v1 {

using XH::TERM::v1::Terminal;

class Shell;
class ShellManager;

/** @brief 命令回调：argv[0] 为命令名；返回 0 成功，非 0 显示为错误码。 */
using CommandFn = int (*)(Shell &sh, int argc, char *const *argv);

/** @brief 一条命令注册项（名字为常量字符串，不复制）。 */
struct Command {
  const char *name; /**< 命令名（区分大小写） */
  const char *help; /**< 单行帮助 */
  CommandFn fn;     /**< 回调 */
};

/* ------------------------------------------------------------------------- */
/* 流：每实例一对，继承标准 iostream                                          */
/* ------------------------------------------------------------------------- */

/** @brief Shell 的输出流（写入路由：前台直发终端，后台进背板缓冲）。 */
class ShellOStream : public std::ostream {
 public:
  explicit ShellOStream(Shell &owner);
  ~ShellOStream() override;

 private:
  class Buf;
  Buf *buf_;
};

/** @brief Shell 的输入流（从实例输入环取已到字节；非阻塞语义）。 */
class ShellIStream : public std::istream {
 public:
  explicit ShellIStream(Shell &owner);
  ~ShellIStream() override;

 private:
  class Buf;
  Buf *buf_;
};

/* ------------------------------------------------------------------------- */
/* Shell 实例                                                                 */
/* ------------------------------------------------------------------------- */

/**
 * @brief 一个 Shell 实例：命令管道 + 行编辑状态 + 输入/背板缓冲。
 *
 * 生命周期由 ShellManager 管理（Create/Close），用户不直接构造。
 */
class Shell {
 public:
  /** @brief 输出流：printf 风格可用 sh.out() << ...；命令内即 std::cout 替身。 */
  std::ostream &out();
  /** @brief 输入流：命令内读交互输入（非阻塞，无数据返回 EOF）。 */
  std::istream &in();

  /** @brief 注册命令（写入管理器共享命令表）。 */
  XH_Status Register(const Command &cmd);
  /** @brief 便捷注册（不含 help 字段版本）。 */
  XH_Status Register(const char *name, CommandFn fn) { return Register(Command{name, "", fn}); }

  const char *name() const;
  /** @brief 因缓冲满被丢弃的字节数（输入环 + 背板合并计数）。 */
  uint32_t dropped() const;
  /** @brief 已执行的命令条数。 */
  uint32_t executed() const;
  bool isForeground() const;

  Shell();
  ~Shell();
  Shell(const Shell &) = delete;
  Shell &operator=(const Shell &) = delete;

 private:
  friend class ShellManager;
  friend class ShellOStream;
  friend class ShellIStream;

  /* 行编辑 */
  void Feed(uint8_t byte);      /* 泵投喂一个字节 */
  void PumpInput();             /* 消费输入环里的字节（行编辑/执行） */
  void ExecuteLine();
  void PrintPrompt();
  void EchoByte(uint8_t byte);

  /* 输出路由 */
  void Emit(const char *data, uint32_t len);
  void FlushBacklog();
  std::streambuf *InputStreambuf();

  bool used_ = false;
  bool foreground_ = false;
  char name_[XH_SHELL_NAME_MAX] = {0};

  char line_[XH_SHELL_LINE_MAX] = {0};
  uint16_t line_len_ = 0;
  char *argv_[XH_SHELL_ARGS_MAX] = {0};

  uint8_t input_[XH_SHELL_INPUT_RING] = {0};
  uint16_t in_head_ = 0;
  uint16_t in_tail_ = 0;
  uint16_t in_count_ = 0;

  char backlog_[XH_SHELL_BACKLOG] = {0};
  uint16_t backlog_len_ = 0;

  volatile uint32_t dropped_ = 0;
  volatile uint32_t executed_ = 0;

  ShellManager *mgr_ = nullptr;
  ShellOStream *out_ = nullptr;
  ShellIStream *in_ = nullptr;
};

/* ------------------------------------------------------------------------- */
/* 管理器：绑定终端、实例池、泵、管理 TUI                                     */
/* ------------------------------------------------------------------------- */

/**
 * @brief Shell 管理器：一个物理终端上的一组 Shell 实例。
 *
 * 绑定终端时以 XH_TERM_FEATURE_SHELL 登记占用——若该端口已被 Terminal(1)
 * 占用，Attach 返回 XH_STATUS_BUSY（1/3 复用禁令的运行期兜底）。
 */
class ShellManager {
 public:
  struct Config {
    Terminal *terminal = nullptr;   /**< 必填：已 Attach 的终端 */
    const char *prompt = "xsh> ";   /**< 提示符 */
    uint8_t hotkey = XH_SHELL_HOTKEY; /**< 进入管理 TUI 的快捷键 */
  };

  /** @brief 绑定终端并创建首个实例。 */
  static XH_Status Attach(const Config &cfg, ShellManager **out);
  /** @brief 解绑：关闭所有实例、释放绑定。 */
  static void Detach(ShellManager *mgr);
  /** @brief 当前管理器（未初始化返回 nullptr）。 */
  static ShellManager *Current();

  /** @brief 新建实例；池满返回 NO_MEM（并打印明确提示）。 */
  XH_Status Create(const char *name, Shell **out);
  /** @brief 关闭实例（不可关闭最后一个；至少保留一个前台）。 */
  XH_Status Close(Shell *sh);

  Shell *foreground();
  /** @brief 按序号切前台（0..count-1）。 */
  XH_Status SetForeground(uint32_t index);
  uint32_t count() const { return count_; }

  /* ---- 只读访问器（供内建命令与调试打印；不暴露可变内部状态） ---- */
  Terminal *terminal() const { return term_; }
  uint32_t command_count() const { return cmd_count_; }
  const Command &command_at(uint32_t i) const { return cmds_[i]; }
  /** @brief 按池槽位取实例（未使用返回 nullptr）。 */
  const Shell *instance_at(uint32_t slot) const
  {
    return (slot < XH_SHELL_MAX_INSTANCES && pool_[slot].used_) ? &pool_[slot] : nullptr;
  }

  /**
   * @brief 泵：从终端读取并分发。**必须在多实例下持续调用**。
   * @note  典型调用点：一个专用任务里 osDelay(5) 循环，或主循环轮询。
   */
  void Pump();

  /** @brief 运行期占用/分配快照（供 deeds 命令打印）。 */
  void PrintDeeds();

  XH_Status Register(const Command &cmd);

 private:
  friend class Shell;

  void FeedForeground(uint8_t byte);
  void EnterMgmt();
  void LeaveMgmt();
  void DrawMgmt();
  void HandleMgmtKey(uint8_t byte);
  void Dispatch(const Command &cmd, Shell &sh, int argc, char *const *argv);

  Terminal *term_ = nullptr;
  const char *prompt_ = "xsh> ";
  uint8_t hotkey_ = XH_SHELL_HOTKEY;
  bool mgmt_ = false;
  volatile bool exit_req_ = false;

  Shell pool_[XH_SHELL_MAX_INSTANCES];
  uint32_t count_ = 0;
  Shell *fg_ = nullptr;

  Command cmds_[XH_SHELL_MAX_COMMANDS];
  uint32_t cmd_count_ = 0;

  /** 管理 TUI 的状态行（例如池满拒绝的原因）——画在屏幕上而不是被清屏冲掉 */
  char status_[48] = {0};

  /* 泵的读缓冲（跨调用保留，避免丢半个转义序列） */
  uint8_t rx_[64] = {0};
};

}  // namespace v1
}  // namespace SHELL
}  // namespace XH

/* ------------------------------------------------------------------------- */
/* 集成层注册入口（仅对应目标存在时声明与编译；由 Attach 自动调用）           */
/* ------------------------------------------------------------------------- */
#ifdef XH_TERM_HAS_SWD
namespace XH { namespace SHELL { inline namespace v1 {
void RegisterSwdCommands(ShellManager &mgr);
} } }
#endif
#ifdef XH_TERM_HAS_TELEMETRY
namespace XH { namespace SHELL { inline namespace v1 {
void RegisterTelemetryCommands(ShellManager &mgr);
} } }
#endif

#endif /* XH_SHELL_HPP */
