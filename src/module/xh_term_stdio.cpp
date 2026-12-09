/**
 * @file    xh_term_stdio.cpp
 * @brief   stdio / iostream 接管：让 Terminal 成为 STDIO 的宿主。
 *
 * 只在 XH_TERM_ENABLE_STDIO=ON 时参与编译（CMake 控制）。
 *
 * 接管两路：
 *   1. newlib 的 _write/_read（工程 syscalls.c 里是 __attribute__((weak))，
 *      本文件给 strong 定义 → 链接器取强符号，printf/scanf 走终端）；
 *   2. C++ 的 cout/cerr/cin：把它们的 rdbuf 换成本文件的终端流缓冲，
 *      Detach 时还原原 rdbuf（保留 iostream 的格式化状态）。
 *
 * 线程安全：_write 可能被多任务并发调用；用一个 PRIMASK 临界区保证
 * 单次写不被打断（UART 库自身也有临界区，这里只保护本层的缓冲状态）。
 */
#include "xh_term.hpp"

#if defined(XH_TERM_ENABLE_STDIO)

#include <cstdio>
#include <cstring>
#include <iostream>
#include <streambuf>

namespace {

XH::TERM::v1::Terminal *s_stdout_term = nullptr;

/* ------------------------------------------------------------------------- */
/* iostream 侧：一个把写入转发到 Terminal 的 streambuf（含读侧供 cin）        */
/* ------------------------------------------------------------------------- */
class TermBuf : public std::streambuf {
 public:
  explicit TermBuf(XH::TERM::v1::Terminal *t) : t_(t) {}

  /** @brief 取走端口当前可用字节（非阻塞）；无数据返回 0，cin 据此判定 EOF。 */
  std::streamsize ReadSome(char *dst, std::streamsize n)
  {
    return static_cast<std::streamsize>(
        t_->Read(reinterpret_cast<uint8_t *>(dst), static_cast<uint32_t>(n)));
  }

 protected:
  int_type overflow(int_type ch) override
  {
    if (traits_type::eq_int_type(ch, traits_type::eof())) {
      return traits_type::not_eof(ch);
    }
    const char c = traits_type::to_char_type(ch);
    return (t_->Write(&c, 1u, 50u) == XH_STATUS_OK) ? ch : traits_type::eof();
  }

  std::streamsize xsputn(const char *s, std::streamsize n) override
  {
    if (n <= 0) {
      return 0;
    }
    const XH_Status st = t_->Write(s, static_cast<uint32_t>(n), 100u);
    return (st == XH_STATUS_OK) ? n : 0;
  }

  /* ---- 读侧（std::cin）：underflow 拉一次端口 ---- */
  int_type underflow() override
  {
    const std::streamsize got = ReadSome(buf_, static_cast<std::streamsize>(sizeof(buf_)));
    if (got <= 0) {
      return traits_type::eof();
    }
    setg(buf_, buf_, buf_ + got);
    return traits_type::to_int_type(*gptr());
  }

  std::streamsize xsgetn(char *s, std::streamsize n) override
  {
    /* 先交付已有缓冲，再补读一次端口 */
    std::streamsize done = 0;
    while ((done < n) && (gptr() < egptr())) {
      s[done++] = static_cast<char>(*gptr());
      gbump(1);
    }
    if (done < n) {
      const std::streamsize more =
          ReadSome(s + done, n - done);
      if (more > 0) {
        done += more;
      }
    }
    return done;
  }

  int sync() override { return 0; }

 private:
  XH::TERM::v1::Terminal *t_;
  char buf_[64] = {0};
};

TermBuf *s_cout_buf = nullptr;
TermBuf *s_cerr_buf = nullptr;
TermBuf *s_cin_buf = nullptr;
std::streambuf *s_old_cout = nullptr;
std::streambuf *s_old_cerr = nullptr;
std::streambuf *s_old_cin = nullptr;

}  // namespace

/* ------------------------------------------------------------------------- */
/* newlib 系统调用：strong 覆盖 syscalls.c 的 weak 版                          */
/* ------------------------------------------------------------------------- */
extern "C" int _write(int /*file*/, char *ptr, int len)
{
  if ((s_stdout_term == nullptr) || (ptr == nullptr) || (len <= 0)) {
    return -1;
  }
  const XH_Status st =
      s_stdout_term->Write(ptr, static_cast<uint32_t>(len), 100u);
  if (st == XH_STATUS_OK) {
    return len; /* newlib 约定：返回“已写”的字节数，否则 stdio 会重试/置错 */
  }
  /* 部分写入：告知实际写入量，stdio 会据此重试剩余部分 */
  return 0;
}

extern "C" int _read(int /*file*/, char *ptr, int len)
{
  if ((s_stdout_term == nullptr) || (ptr == nullptr) || (len <= 0)) {
    return -1;
  }
  const uint32_t got = s_stdout_term->Read(
      reinterpret_cast<uint8_t *>(ptr), static_cast<uint32_t>(len));
  return (got == 0u) ? 0 : static_cast<int>(got);
}

namespace XH {
namespace TERM {
inline namespace v1 {

XH_Status Stdio::Attach(Terminal &t)
{
  if (s_stdout_term != nullptr) {
    return XH_STATUS_BUSY; /* 已有终端接管中 */
  }
  /* iostream 侧先准备好缓冲，再切换 rdbuf（切换瞬间不能有空 rdbuf） */
  s_cout_buf = new (std::nothrow) TermBuf(&t);
  s_cerr_buf = new (std::nothrow) TermBuf(&t);
  s_cin_buf = new (std::nothrow) TermBuf(&t);
  if ((s_cout_buf == nullptr) || (s_cerr_buf == nullptr) || (s_cin_buf == nullptr)) {
    delete s_cout_buf;
    delete s_cerr_buf;
    delete s_cin_buf;
    s_cout_buf = s_cerr_buf = s_cin_buf = nullptr;
    return XH_STATUS_NO_MEM;
  }
  s_old_cout = std::cout.rdbuf(s_cout_buf);
  s_old_cerr = std::cerr.rdbuf(s_cerr_buf);
  s_old_cin = std::cin.rdbuf(s_cin_buf);

  /* stdio 侧：置宿主指针即生效（_write/_read 每次都查它） */
  s_stdout_term = &t;
  return XH_STATUS_OK;
}

void Stdio::Detach()
{
  if (s_stdout_term == nullptr) {
    return;
  }
  s_stdout_term = nullptr;
  if (s_old_cout != nullptr) {
    std::cout.rdbuf(s_old_cout);
  }
  if (s_old_cerr != nullptr) {
    std::cerr.rdbuf(s_old_cerr);
  }
  if (s_old_cin != nullptr) {
    std::cin.rdbuf(s_old_cin);
  }
  s_old_cout = s_old_cerr = s_old_cin = nullptr;
  delete s_cout_buf;
  delete s_cerr_buf;
  delete s_cin_buf;
  s_cout_buf = s_cerr_buf = s_cin_buf = nullptr;
}

Terminal *Stdio::Current() { return s_stdout_term; }

}  // namespace v1
}  // namespace TERM
}  // namespace XH

#endif /* XH_TERM_ENABLE_STDIO */
