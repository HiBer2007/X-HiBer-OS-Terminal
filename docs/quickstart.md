# 快速开始

从零把 X-HiBer-OS-Terminal 接进一个 STM32F4 + FreeRTOS 工程。

## 1. 依赖

- X-HiBer-OS（状态码、临界区、线程、互斥量、毫秒节拍）
- X-HiBer-UART（端口实例与收发）
- newlib-nano + libstdc++（Shell 与 iostream 接管需要）

## 2. 接入构建

```cmake
add_subdirectory(submodules/X-HiBer-OS)
add_subdirectory(submodules/X-HiBer-UART)

set(XH_TERM_PROFILES "xterm" CACHE STRING "")
set(XH_TERM_ENABLE_STDIO ON  CACHE BOOL "")
set(XH_TERM_ENABLE_SHELL ON  CACHE BOOL "")
add_subdirectory(submodules/X-HiBer-OS-Terminal)

target_link_libraries(${PROJECT_NAME} PRIVATE xhiber_os xhiber_uart xhiber_term)
```

## 3. 声明端口占用

在**持有该端口的那份源文件**里声明，而不是随便找个公共头文件：

```cpp
#include "xh_term_claim.hpp"

namespace XH::TERM::v1 {
/* ① 类型层：本 TU 占用 6 号端口（uart6），整栈用途是 Shell */
template <> struct PortToken<6> { using Feature = ShellTag; };
/* ② 实体层：唯一名凭据，跨 TU 重复即链接失败 */
XH_TERM_DEFINE_DEED(6, log);
}  // namespace XH::TERM::v1
```

端口号只用于类型区分与调试识别；真正的身份是凭据里的端口名（此处 `"log"`）。

## 4. 注册 UART 端口

终端不直接碰 HAL，它绑定的是 X-HiBer-UART 的端口实例：

```cpp
void *uart_log = nullptr;
XH_UART_PortCfg uart_cfg = {
    .kind = XH_UART_KIND_USART,
    .instance = &huart6,
    .baud = 115200u,
    .name = "log",
};
(void)XH_UART_v1_Init();
(void)XH_UART_v1_Register(&uart_cfg, &uart_log);
(void)XH_UART_v1_Start();
```

## 5. 初始化终端与 Shell（任务上下文）

```cpp
#include "xh_term.hpp"
#include "xh_shell.hpp"

void ConsoleTask(void *arg)
{
  XH::TERM::v1::Terminal::Config tcfg;
  tcfg.port      = uart_log;
  tcfg.port_name = "log";
  tcfg.profile   = &XH_TERM_Profile_xterm;
  tcfg.feature   = XH_TERM_FEATURE_SHELL;   // 整栈用途：Terminal + Shell

  XH::TERM::v1::Terminal *term = nullptr;
  if (XH::TERM::v1::Terminal::Attach(tcfg, &term) != XH_STATUS_OK) {
    return;
  }
  (void)XH::TERM::v1::Stdio::Attach(*term);      // 需要 printf/cout 才调用

  XH::SHELL::v1::ShellManager::Config scfg;
  scfg.terminal = term;
  scfg.prompt   = "xsh> ";
  XH::SHELL::v1::ShellManager *mgr = nullptr;
  if (XH::SHELL::v1::ShellManager::Attach(scfg, &mgr) != XH_STATUS_OK) {
    return;
  }
  mgr->Register({"hello", "colored greeting", [](XH::SHELL::v1::Shell &sh, int, char *const *) {
                   sh.out() << "hello\r\n";
                   return 0;
                 }});

  for (;;) {
    mgr->Pump();
    XH_OS_v1_Delay(5u);
  }
}
```

> 命令回调是普通函数指针，上面用 lambda 仅为示意；无捕获 lambda 可隐式转换。

## 6. 收尾：单一写者

终端接管端口后，把工程里原来的日志输出一起改到终端上：

```cpp
void Log(const char *text)
{
  if (term != nullptr) {
    (void)term->Write(text, static_cast<uint32_t>(strlen(text)), 50u);
    return;
  }
  /* 未接管时的原路径（HAL 轮询等） */
}
```

否则同一 UART 上会有两个写者，字节互相踩。

## 7. 常见问题

**命令没反应**：先确认端口只有一个读者。工程里若还有别处 `XH_UART_v1_Read`
同一句柄（例如老的 UART 回环自检），它会把输入抢走。

**上电后终端没有任何输出**：检查 Attach 是否发生在 `XH_UART_v1_Start()` 之后，
以及是否在任务上下文（写入超时依赖 RTOS tick）。

**链接报 `undefined reference to putwc`**：保持
`XH_TERM_NEWLIB_WCHAR_STUBS=ON`（默认）；它编译进一组强定义桩并强制抽取。

**同端口被两处占用**：编译期报 `redefinition of 'PortToken<N>'`（同 TU），
或链接期报 `multiple definition of 'PortDeed_<名字>'`（跨 TU），
或运行时 `Attach` 返回 `BUSY`（命名不一致的漏网）。
