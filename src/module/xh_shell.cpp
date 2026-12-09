/**
 * @file    xh_shell.cpp
 * @brief   Shell 组件实现：实例池、ostream/istream 流、行编辑、命令分派、
 *          多实例泵与管理 TUI。
 *
 * 设计要点（对应需求）：
 *   - 多实例：pool_ + fg_ 前台指针；后台输出进 backlog，前台切换时刷出；
 *   - 持续读缓冲：Pump() 每次都把端口读空并投喂，与实例数无关；
 *     输入环满 → 丢字节并计数（dropped），绝不阻塞；
 *   - 内存护栏：实例池固定；构造流失败 → Create 返回 NO_MEM，不分配。
 */
#include "xh_shell.hpp"

#include <cstring>

namespace XH {
namespace SHELL {
inline namespace v1 {

namespace {

/** 极简无符号十进制（避免引入 printf，省 flash）。 */
uint32_t ToDec(uint32_t v, char *buf, uint32_t cap)
{
  char tmp[10];
  uint32_t n = 0u;
  do {
    tmp[n++] = static_cast<char>('0' + (v % 10u));
    v /= 10u;
  } while ((v != 0u) && (n < sizeof(tmp)));
  if ((n + 1u) > cap) {
    return 0u;
  }
  for (uint32_t i = 0u; i < n; ++i) {
    buf[i] = tmp[n - 1u - i];
  }
  buf[n] = '\0';
  return n;
}

/** 单例管理器槽（Attach/Detach 维护；零动态分配）。 */
ShellManager *g_mgr = nullptr;

}  // namespace

/* ========================================================================= */
/* 输出流                                                                     */
/* ========================================================================= */

class ShellOStream::Buf : public std::streambuf {
 public:
  explicit Buf(Shell &owner) : owner_(owner) {}

 protected:
  int_type overflow(int_type ch) override
  {
    if (traits_type::eq_int_type(ch, traits_type::eof())) {
      return traits_type::not_eof(ch);
    }
    const char c = traits_type::to_char_type(ch);
    owner_.Emit(&c, 1u);
    return ch;
  }

  std::streamsize xsputn(const char *s, std::streamsize n) override
  {
    if (n <= 0) {
      return 0;
    }
    owner_.Emit(s, static_cast<uint32_t>(n));
    return n;
  }

  int sync() override { return 0; }

 private:
  Shell &owner_;
};

ShellOStream::ShellOStream(Shell &owner) : std::ostream(nullptr), buf_(new Buf(owner))
{
  rdbuf(buf_);
}

ShellOStream::~ShellOStream()
{
  rdbuf(nullptr);
  delete buf_;
}

/* ========================================================================= */
/* 输入流                                                                     */
/* ========================================================================= */

class ShellIStream::Buf : public std::streambuf {
 public:
  explicit Buf(Shell &owner) : owner_(owner) {}

 protected:
  /** 从实例输入环取字节；无数据 → EOF（非阻塞语义）。 */
  int_type underflow() override
  {
    if (owner_.in_count_ == 0u) {
      return traits_type::eof();
    }
    while ((owner_.in_count_ > 0u) && (n_ < sizeof(buf_))) {
      buf_[n_++] = static_cast<char>(owner_.input_[owner_.in_tail_]);
      owner_.in_tail_ = static_cast<uint16_t>((owner_.in_tail_ + 1u) % XH_SHELL_INPUT_RING);
      owner_.in_count_--;
    }
    if (n_ == 0u) {
      return traits_type::eof();
    }
    setg(buf_, buf_, buf_ + n_);
    n_ = 0;
    return traits_type::to_int_type(*gptr());
  }

 private:
  Shell &owner_;
  char buf_[32] = {0};
  uint32_t n_ = 0;
};

ShellIStream::ShellIStream(Shell &owner) : std::istream(nullptr), buf_(new Buf(owner))
{
  rdbuf(buf_);
}

ShellIStream::~ShellIStream()
{
  rdbuf(nullptr);
  delete buf_;
}

/* ========================================================================= */
/* Shell 实例                                                                 */
/* ========================================================================= */

Shell::Shell() = default;

Shell::~Shell()
{
  delete out_;
  delete in_;
  out_ = nullptr;
  in_ = nullptr;
}

std::ostream &Shell::out()
{
  if (out_ == nullptr) {
    out_ = new ShellOStream(*this);
  }
  return *out_;
}

std::istream &Shell::in()
{
  if (in_ == nullptr) {
    in_ = new ShellIStream(*this);
  }
  return *in_;
}

XH_Status Shell::Register(const Command &cmd)
{
  return (mgr_ != nullptr) ? mgr_->Register(cmd) : XH_STATUS_STATE_ERR;
}

const char *Shell::name() const { return name_; }
uint32_t Shell::dropped() const { return dropped_; }
uint32_t Shell::executed() const { return executed_; }
bool Shell::isForeground() const { return foreground_; }

void Shell::Emit(const char *data, uint32_t len)
{
  if ((data == nullptr) || (len == 0u)) {
    return;
  }
  /* 前台直发；后台进背板（满则丢并计数） */
  if (foreground_ && (mgr_ != nullptr) && (mgr_->term_ != nullptr)) {
    (void)mgr_->term_->Write(data, len, 50u);
    return;
  }
  for (uint32_t i = 0u; i < len; ++i) {
    if (backlog_len_ < XH_SHELL_BACKLOG) {
      backlog_[backlog_len_++] = data[i];
    } else {
      dropped_++;
    }
  }
}

void Shell::FlushBacklog()
{
  if ((backlog_len_ == 0u) || (mgr_ == nullptr) || (mgr_->term_ == nullptr)) {
    return;
  }
  (void)mgr_->term_->Write(backlog_, backlog_len_, 50u);
  backlog_len_ = 0u;
}

void Shell::Feed(uint8_t byte)
{
  if (in_count_ >= XH_SHELL_INPUT_RING) {
    dropped_++; /* 输入环满：丢弃最晚的字符并计数（持续读取但不阻塞） */
    return;
  }
  input_[in_head_] = byte;
  in_head_ = static_cast<uint16_t>((in_head_ + 1u) % XH_SHELL_INPUT_RING);
  in_count_++;
}

void Shell::EchoByte(uint8_t byte)
{
  const char c = static_cast<char>(byte);
  Emit(&c, 1u);
}

void Shell::PrintPrompt()
{
  if (mgr_ == nullptr) {
    return;
  }
  Emit(mgr_->prompt_, static_cast<uint32_t>(std::strlen(mgr_->prompt_)));
}

void Shell::PumpInput()
{
  /* 消费输入环：一次一行，绝不阻塞 */
  while (in_count_ > 0u) {
    const uint8_t b = input_[in_tail_];
    in_tail_ = static_cast<uint16_t>((in_tail_ + 1u) % XH_SHELL_INPUT_RING);
    in_count_--;

    if ((b == '\r') || (b == '\n')) {
      Emit("\r\n", 2u);
      ExecuteLine();
      if (!used_) {
        return; /* 命令里关掉了自己 */
      }
      PrintPrompt();
      continue;
    }
    if ((b == 0x7Fu) || (b == 0x08u)) { /* 退格 */
      if (line_len_ > 0u) {
        line_len_--;
        Emit("\b \b", 3u);
      }
      continue;
    }
    if (b == 0x03u) { /* Ctrl+C：放弃当前行 */
      line_len_ = 0u;
      Emit("^C\r\n", 4u);
      PrintPrompt();
      continue;
    }
    if ((b >= 0x20u) && (b <= 0x7Eu)) {
      if (line_len_ < (XH_SHELL_LINE_MAX - 1u)) {
        line_[line_len_++] = static_cast<char>(b);
        EchoByte(b);
      } else {
        dropped_++; /* 行满：丢字符并计数 */
      }
    }
    /* 其它控制字符忽略 */
  }
}

void Shell::ExecuteLine()
{
  line_[line_len_] = '\0';
  const uint16_t len = line_len_;
  line_len_ = 0u;
  if (len == 0u) {
    return;
  }

  /* 按空白切分（就地写入 '\0'） */
  int argc = 0;
  uint16_t i = 0u;
  while (i < len) {
    while ((i < len) && ((line_[i] == ' ') || (line_[i] == '\t'))) {
      i++;
    }
    if (i >= len) {
      break;
    }
    if (static_cast<uint32_t>(argc) >= (XH_SHELL_ARGS_MAX - 1u)) {
      break;
    }
    argv_[argc++] = &line_[i];
    while ((i < len) && (line_[i] != ' ') && (line_[i] != '\t')) {
      i++;
    }
    line_[i] = '\0';
    i++;
  }
  if ((argc == 0) || (mgr_ == nullptr)) {
    return;
  }
  argv_[argc] = nullptr;

  for (uint32_t c = 0u; c < mgr_->cmd_count_; ++c) {
    if (std::strcmp(mgr_->cmds_[c].name, argv_[0]) == 0) {
      mgr_->Dispatch(mgr_->cmds_[c], *this, argc, argv_);
      executed_++;
      return;
    }
  }
  out() << "unknown command: " << argv_[0] << "  (try 'help')\r\n";
}

/* ========================================================================= */
/* 管理器                                                                     */
/* ========================================================================= */

namespace {

/** 内建命令：help */
int CmdHelp(Shell &sh, int argc, char *const *argv)
{
  (void)argc;
  (void)argv;
  ShellManager *m = ShellManager::Current();
  if (m == nullptr) {
    return 1;
  }
  sh.out() << "commands:\r\n";
  for (uint32_t i = 0u; i < m->command_count(); ++i) {
    const Command &c = m->command_at(i);
    sh.out() << "  " << c.name;
    if ((c.help != nullptr) && (c.help[0] != '\0')) {
      sh.out() << " - " << c.help;
    }
    sh.out() << "\r\n";
  }
  return 0;
}

/** 内建命令：clear */
int CmdClear(Shell &sh, int argc, char *const *argv)
{
  (void)sh;
  (void)argc;
  (void)argv;
  ShellManager *m = ShellManager::Current();
  if (m == nullptr) {
    return 1;
  }
  m->terminal()->Clear();
  m->terminal()->Home();
  return 0;
}

/** 内建命令：shells（实例分配情况） */
int CmdShells(Shell &sh, int argc, char *const *argv)
{
  (void)argc;
  (void)argv;
  ShellManager *m = ShellManager::Current();
  if (m == nullptr) {
    return 1;
  }
  char num[12];
  sh.out() << "shell instances: ";
  (void)ToDec(m->count(), num, sizeof(num));
  sh.out() << num << " / " << static_cast<int>(XH_SHELL_MAX_INSTANCES) << "\r\n";
  for (uint32_t i = 0u; i < XH_SHELL_MAX_INSTANCES; ++i) {
    const Shell *inst = m->instance_at(i);
    if (inst == nullptr) {
      continue;
    }
    (void)ToDec(i, num, sizeof(num));
    sh.out() << "  [" << num << "] " << inst->name();
    if (inst->isForeground()) {
      sh.out() << "  (fg)";
    }
    sh.out() << "  dropped=";
    (void)ToDec(inst->dropped(), num, sizeof(num));
    sh.out() << num << "\r\n";
  }
  return 0;
}

/** 内建命令：deeds（端口占用情况） */
int CmdDeeds(Shell &sh, int argc, char *const *argv)
{
  (void)sh;
  (void)argc;
  (void)argv;
  ShellManager *m = ShellManager::Current();
  if (m == nullptr) {
    return 1;
  }
  m->PrintDeeds();
  return 0;
}

/** 内建命令：exit（关闭当前实例） */
int CmdExit(Shell &sh, int argc, char *const *argv)
{
  (void)argc;
  (void)argv;
  ShellManager *m = ShellManager::Current();
  if (m == nullptr) {
    return 1;
  }
  return (m->Close(&sh) == XH_STATUS_OK) ? 0 : 1;
}

}  // namespace

XH_Status ShellManager::Attach(const Config &cfg, ShellManager **out)
{
  if ((cfg.terminal == nullptr) || (out == nullptr)) {
    return XH_STATUS_ARG_ERR;
  }
  /* 以 Shell(3) 身份登记该端口；若已被 Terminal(1) 占用 → BUSY。
     （跨 TU 命名违反约定时的运行期兜底；正常由链接期拦掉。） */
  const XH_Status st = XH_TERM_v1_RegisterBinding(
      cfg.terminal->port_name(), cfg.terminal->port(), XH_TERM_FEATURE_SHELL);
  if (st != XH_STATUS_OK) {
    return st;
  }
  /* 静态单例：一个物理终端一个管理器 */
  static ShellManager s_mgr;
  s_mgr.term_ = cfg.terminal;
  s_mgr.prompt_ = (cfg.prompt != nullptr) ? cfg.prompt : "xsh> ";
  s_mgr.hotkey_ = cfg.hotkey;
  s_mgr.count_ = 0u;
  s_mgr.fg_ = nullptr;
  s_mgr.mgmt_ = false;
  s_mgr.exit_req_ = false;
  s_mgr.cmd_count_ = 0u;
  g_mgr = &s_mgr;

  /* 内建命令 */
  (void)s_mgr.Register(Command{"help", "list commands", CmdHelp});
  (void)s_mgr.Register(Command{"clear", "clear screen", CmdClear});
  (void)s_mgr.Register(Command{"shells", "list shell instances", CmdShells});
  (void)s_mgr.Register(Command{"deeds", "port occupancy", CmdDeeds});
  (void)s_mgr.Register(Command{"exit", "close this shell", CmdExit});

  /* 集成层：目标存在时才编译，这里同名开关也只在编译期有效 */
#ifdef XH_TERM_HAS_SWD
  RegisterSwdCommands(s_mgr);
#endif
#ifdef XH_TERM_HAS_TELEMETRY
  RegisterTelemetryCommands(s_mgr);
#endif

  Shell *first = nullptr;
  const XH_Status cs = s_mgr.Create("sh0", &first);
  if (cs != XH_STATUS_OK) {
    g_mgr = nullptr;
    (void)XH_TERM_v1_UnregisterBinding(cfg.terminal->port());
    return cs;
  }
  *out = &s_mgr;
  return XH_STATUS_OK;
}

void ShellManager::Detach(ShellManager *mgr)
{
  if ((mgr == nullptr) || (mgr != g_mgr)) {
    return;
  }
  for (uint32_t i = 0u; i < XH_SHELL_MAX_INSTANCES; ++i) {
    Shell &sh = mgr->pool_[i];
    /* Shell 不可拷贝：逐字段复位（析构函数负责释放流对象） */
    sh.used_ = false;
    sh.foreground_ = false;
    sh.mgr_ = nullptr;
    sh.line_len_ = 0u;
    sh.in_head_ = 0u;
    sh.in_tail_ = 0u;
    sh.in_count_ = 0u;
    sh.backlog_len_ = 0u;
    sh.dropped_ = 0u;
    sh.executed_ = 0u;
    sh.name_[0] = '\0';
    delete sh.out_;
    delete sh.in_;
    sh.out_ = nullptr;
    sh.in_ = nullptr;
  }
  if (mgr->term_ != nullptr) {
    (void)XH_TERM_v1_UnregisterBinding(mgr->term_->port());
  }
  mgr->count_ = 0u;
  mgr->fg_ = nullptr;
  g_mgr = nullptr;
}

ShellManager *ShellManager::Current() { return g_mgr; }

XH_Status ShellManager::Register(const Command &cmd)
{
  if ((cmd.name == nullptr) || (cmd.fn == nullptr)) {
    return XH_STATUS_ARG_ERR;
  }
  for (uint32_t i = 0u; i < cmd_count_; ++i) {
    if (std::strcmp(cmds_[i].name, cmd.name) == 0) {
      cmds_[i] = cmd; /* 同名覆盖 */
      return XH_STATUS_OK;
    }
  }
  if (cmd_count_ >= XH_SHELL_MAX_COMMANDS) {
    return XH_STATUS_FULL; /* 命令表满：拒绝（不扩容） */
  }
  cmds_[cmd_count_++] = cmd;
  return XH_STATUS_OK;
}

XH_Status ShellManager::Create(const char *name, Shell **out)
{
  if (out == nullptr) {
    return XH_STATUS_ARG_ERR;
  }
  /* 实例池满 → 拒绝（内存护栏：不做任何动态分配） */
  if (count_ >= XH_SHELL_MAX_INSTANCES) {
    if (fg_ != nullptr) {
      fg_->out() << "shell pool exhausted (" << static_cast<int>(XH_SHELL_MAX_INSTANCES)
                 << "/" << static_cast<int>(XH_SHELL_MAX_INSTANCES)
                 << "), cannot create new instance\r\n";
    }
    return XH_STATUS_NO_MEM;
  }
  for (uint32_t i = 0u; i < XH_SHELL_MAX_INSTANCES; ++i) {
    Shell &sh = pool_[i];
    if (sh.used_) {
      continue;
    }
    /* 分配流缓冲（构造失败说明内存不足 → 拒绝新实例） */
    delete sh.out_;
    delete sh.in_;
    sh.out_ = new ShellOStream(sh);
    sh.in_ = new ShellIStream(sh);
    if ((sh.out_ == nullptr) || (sh.in_ == nullptr)) {
      delete sh.out_;
      delete sh.in_;
      sh.out_ = nullptr;
      sh.in_ = nullptr;
      return XH_STATUS_NO_MEM;
    }
    sh.used_ = true;
    sh.mgr_ = this;
    sh.line_len_ = 0u;
    sh.in_head_ = 0u;
    sh.in_tail_ = 0u;
    sh.in_count_ = 0u;
    sh.backlog_len_ = 0u;
    sh.dropped_ = 0u;
    sh.executed_ = 0u;
    {
      const char *nm = (name != nullptr) ? name : "sh";
      uint32_t k = 0u;
      for (; (k < (XH_SHELL_NAME_MAX - 1u)) && (nm[k] != '\0'); ++k) {
        sh.name_[k] = nm[k];
      }
      sh.name_[k] = '\0';
    }
    /* 新实例成为前台；旧前台转后台 */
    if (fg_ != nullptr) {
      fg_->foreground_ = false;
    }
    sh.foreground_ = true;
    fg_ = &sh;
    count_++;
    sh.PrintPrompt();
    *out = &sh;
    return XH_STATUS_OK;
  }
  return XH_STATUS_NO_MEM;
}

XH_Status ShellManager::Close(Shell *sh)
{
  if ((sh == nullptr) || !sh->used_ || (sh->mgr_ != this)) {
    return XH_STATUS_ARG_ERR;
  }
  if (count_ <= 1u) {
    /* 至少保留一个实例：拒绝关闭最后一个 */
    sh->out() << "cannot close the last shell\r\n";
    return XH_STATUS_STATE_ERR;
  }
  const bool was_fg = sh->foreground_;
  sh->used_ = false;
  sh->foreground_ = false;
  sh->mgr_ = nullptr;
  delete sh->out_;
  delete sh->in_;
  sh->out_ = nullptr;
  sh->in_ = nullptr;
  count_--;
  if (was_fg) {
    /* 前台关闭：切到任意存活实例 */
    fg_ = nullptr;
    for (uint32_t i = 0u; i < XH_SHELL_MAX_INSTANCES; ++i) {
      if (pool_[i].used_) {
        fg_ = &pool_[i];
        break;
      }
    }
    if (fg_ != nullptr) {
      fg_->foreground_ = true;
      fg_->FlushBacklog();
      fg_->PrintPrompt();
    }
  }
  return XH_STATUS_OK;
}

Shell *ShellManager::foreground() { return fg_; }

XH_Status ShellManager::SetForeground(uint32_t index)
{
  uint32_t seen = 0u;
  for (uint32_t i = 0u; i < XH_SHELL_MAX_INSTANCES; ++i) {
    if (!pool_[i].used_) {
      continue;
    }
    if (seen == index) {
      if (fg_ == &pool_[i]) {
        return XH_STATUS_OK;
      }
      if (fg_ != nullptr) {
        fg_->foreground_ = false;
      }
      fg_ = &pool_[i];
      fg_->foreground_ = true;
      fg_->FlushBacklog();
      fg_->PrintPrompt();
      return XH_STATUS_OK;
    }
    seen++;
  }
  return XH_STATUS_OUT_OF_RANGE;
}

void ShellManager::Dispatch(const Command &cmd, Shell &sh, int argc, char *const *argv)
{
  const int rc = cmd.fn(sh, argc, argv);
  if (rc != 0) {
    sh.out() << "error: " << rc << "\r\n";
  }
}

void ShellManager::FeedForeground(uint8_t byte)
{
  if (fg_ != nullptr) {
    fg_->Feed(byte);
  }
}

void ShellManager::EnterMgmt()
{
  mgmt_ = true;
  DrawMgmt();
}

void ShellManager::LeaveMgmt()
{
  mgmt_ = false;
  if (term_ != nullptr) {
    term_->Clear();
    term_->Home();
    term_->Reset();
  }
  if (fg_ != nullptr) {
    fg_->FlushBacklog();
    fg_->PrintPrompt();
  }
}

void ShellManager::DrawMgmt()
{
  if (term_ == nullptr) {
    return;
  }
  term_->Clear();
  term_->Home();
  term_->Color(XH_TERM_COLOR_CYAN);
  term_->WriteStr("=== Shell Manager ===\r\n");
  term_->Reset();

  uint32_t idx = 0u;
  for (uint32_t i = 0u; i < XH_SHELL_MAX_INSTANCES; ++i) {
    if (!pool_[i].used_) {
      continue;
    }
    char num[12];
    (void)ToDec(idx, num, sizeof(num));
    if (pool_[i].foreground_) {
      term_->Color(XH_TERM_COLOR_GREEN);
    }
    term_->WriteStr(pool_[i].foreground_ ? " * " : "   ");
    term_->WriteStr(num);
    term_->WriteStr(": ");
    term_->WriteStr(pool_[i].name_);
    if (pool_[i].foreground_) {
      term_->WriteStr("  (foreground)");
    }
    term_->Reset();
    term_->WriteStr("\r\n");
    idx++;
  }
  term_->Color(XH_TERM_COLOR_YELLOW);
  term_->WriteStr("\r\n n: new   x: close   <num>: switch   ESC/Enter: back\r\n");
  if (status_[0] != '\0') {
    term_->Color(XH_TERM_COLOR_RED);
    term_->WriteStr(" ! ");
    term_->WriteStr(status_);
    term_->WriteStr("\r\n");
  }
  term_->Reset();
  term_->WriteStr("> ");
}

void ShellManager::HandleMgmtKey(uint8_t byte)
{
  if ((byte == 0x1Bu) || (byte == '\r') || (byte == '\n')) {
    LeaveMgmt();
    return;
  }
  if ((byte == 'n') || (byte == 'N')) {
    Shell *created = nullptr;
    const XH_Status st = Create("sh", &created);
    if (st == XH_STATUS_NO_MEM) {
      /* 池满：把原因写到状态行——Create 里那句提示会被下一次清屏冲掉 */
      const char *msg = "shell pool exhausted, cannot create";
      uint32_t k = 0u;
      for (; (k < (sizeof(status_) - 1u)) && (msg[k] != '\0'); ++k) {
        status_[k] = msg[k];
      }
      status_[k] = '\0';
    } else {
      status_[0] = '\0';
    }
    DrawMgmt();
    return;
  }
  if ((byte == 'x') || (byte == 'X')) {
    if (fg_ != nullptr) {
      const XH_Status st = Close(fg_);
      status_[0] = '\0';
      if (st != XH_STATUS_OK) {
        const char *msg = "cannot close the last shell";
        uint32_t k = 0u;
        for (; (k < (sizeof(status_) - 1u)) && (msg[k] != '\0'); ++k) {
          status_[k] = msg[k];
        }
        status_[k] = '\0';
      }
    }
    DrawMgmt();
    return;
  }
  if ((byte >= '1') && (byte <= '9')) {
    (void)SetForeground(static_cast<uint32_t>(byte - '1'));
    DrawMgmt();
    return;
  }
}

void ShellManager::Pump()
{
  if ((term_ == nullptr) || (fg_ == nullptr)) {
    return;
  }
  const uint32_t got = term_->Read(rx_, sizeof(rx_));
  for (uint32_t i = 0u; i < got; ++i) {
    const uint8_t b = rx_[i];
    if (mgmt_) {
      HandleMgmtKey(b);
      if (fg_ == nullptr) {
        return;
      }
      continue;
    }
    if (b == hotkey_) {
      EnterMgmt();
      continue;
    }
    FeedForeground(b);
  }
  /* 与实例数无关：每次泵都把前台实例的输入环消费掉 */
  if ((fg_ != nullptr) && !mgmt_) {
    fg_->PumpInput();
  }
}

void ShellManager::PrintDeeds()
{
  if (fg_ == nullptr) {
    return;
  }
  std::ostream &o = fg_->out();
  o << "term bindings: ";
  char num[12];
  (void)ToDec(XH_TERM_v1_BindingCount(), num, sizeof(num));
  o << num << "\r\n";
  for (uint32_t i = 0u;; ++i) {
    XH_TERM_BindingInfo info{};
    if (XH_TERM_v1_BindingAt(i, &info) != XH_STATUS_OK) {
      break;
    }
    o << "  " << ((info.name != nullptr) ? info.name : "<anon>");
    o << "  feature=" << static_cast<int>(info.feature);
    o << ((info.feature == XH_TERM_FEATURE_TERM) ? " (Terminal)" : " (Shell)");
    o << "\r\n";
  }
  o << "shell instances: ";
  (void)ToDec(count_, num, sizeof(num));
  o << num << " / " << static_cast<int>(XH_SHELL_MAX_INSTANCES) << "\r\n";
}

}  // namespace v1
}  // namespace SHELL
}  // namespace XH
