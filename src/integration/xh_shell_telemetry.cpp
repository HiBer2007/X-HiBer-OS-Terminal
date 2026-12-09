/**
 * @file    xh_shell_telemetry.cpp
 * @brief   Shell × X-HiBer-Module-Telemetry 集成：
 *          TerminalTransport（把遥测帧直接写进终端）+ `telemetry` 命令族。
 *
 * 仅在目标 xhiber_telemetry 存在且 XH_TERM_ENABLE_SHELL=ON 时编译。
 *
 * 命令：
 *   telemetry on|off    启用/停用绑定到本终端的遥测管道
 *   telemetry stats     打印已发/丢弃/预算跳过
 *   telemetry list      列出管道
 */
#include "xh_shell.hpp"

#include "xh_telemetry.hpp"

#include <cstring>

namespace XH {
namespace SHELL {
inline namespace v1 {

namespace {

/** 把遥测帧直接写进前台终端（非阻塞语义：写不下就丢，不重试）。 */
class TerminalTransport : public XH::Telemetry::v1::Transport {
 public:
  explicit TerminalTransport(ShellManager &mgr) : mgr_(&mgr) {}

  bool Write(const uint8_t *data, size_t len) override
  {
    Terminal *t = (mgr_ != nullptr) ? mgr_->terminal() : nullptr;
    if ((t == nullptr) || (data == nullptr) || (len == 0u)) {
      return false;
    }
    return t->Write(data, static_cast<uint32_t>(len), 10u) == XH_STATUS_OK;
  }

  size_t Mtu() const override { return 128u; }

  bool Ready() const override
  {
    return (mgr_ != nullptr) && (mgr_->terminal() != nullptr);
  }

 private:
  ShellManager *mgr_;
};

TerminalTransport *s_transport = nullptr;
XH::Telemetry::v1::Pipe *s_pipe = nullptr;

int CmdTelemetry(Shell &sh, int argc, char *const *argv)
{
  std::ostream &o = sh.out();
  auto &tel = XH::Telemetry::v1::Telemetry::Instance();

  if (argc < 2) {
    o << "usage: telemetry on|off|stats|list\r\n";
    return 1;
  }
  if (std::strcmp(argv[1], "on") == 0) {
    ShellManager *m = ShellManager::Current();
    if (m == nullptr) {
      return 1;
    }
    if (s_pipe == nullptr) {
      if (!tel.initialized()) {
        (void)tel.Init();
      }
      s_transport = new TerminalTransport(*m);
      if (s_transport == nullptr) {
        o << "no memory for transport\r\n";
        return 1;
      }
      XH::Telemetry::v1::PipeConfig pc;
      pc.name = "term";
      pc.protocol = XH::Telemetry::v1::Protocol::kRawData;
      pc.transport = s_transport;
      pc.period_ms = 10;
      pc.ring_frames = 128; /* RawData 下表示字节数 */
      s_pipe = tel.CreatePipe(pc);
      if (s_pipe == nullptr) {
        o << "pipe pool exhausted\r\n";
        delete s_transport;
        s_transport = nullptr;
        return 1;
      }
      (void)tel.Start();
    }
    s_pipe->SetEnabled(true);
    o << "telemetry: on (pipe 'term')\r\n";
    return 0;
  }
  if (std::strcmp(argv[1], "off") == 0) {
    if (s_pipe != nullptr) {
      s_pipe->SetEnabled(false);
    }
    o << "telemetry: off\r\n";
    return 0;
  }
  if (std::strcmp(argv[1], "stats") == 0) {
    o << "telemetry: init=" << (tel.initialized() ? 1 : 0)
      << " started=" << (tel.started() ? 1 : 0) << "\r\n";
    if (s_pipe != nullptr) {
      o << "  pipe=" << s_pipe->name() << " enabled=" << (s_pipe->enabled() ? 1 : 0)
        << " dropped=";
      char buf[12];
      uint32_t v = s_pipe->dropped();
      uint32_t n = 0u;
      do {
        buf[n++] = static_cast<char>('0' + (v % 10u));
        v /= 10u;
      } while ((v != 0u) && (n < sizeof(buf)));
      while (n > 0u) {
        const char c = buf[--n];
        o << c;
      }
      o << "\r\n";
    }
    o << "  budget_skips=" << static_cast<int>(tel.budget_skips())
      << " busy_us=" << static_cast<int>(tel.busy_us_last()) << "\r\n";
    return 0;
  }
  o << "telemetry: unknown subcommand\r\n";
  return 1;
}

}  // namespace

/** @brief 把 telemetry 命令族注册到管理器。 */
void RegisterTelemetryCommands(ShellManager &mgr)
{
  (void)mgr.Register(Command{"telemetry", "telemetry to terminal (on/off/stats)", CmdTelemetry});
}

}  // namespace v1
}  // namespace SHELL
}  // namespace XH
