# 快速开始

从零把 X-HiBer-OS-Terminal 接进一个 STM32 + FreeRTOS（CMSIS-RTOS V2）工程，
到 PC 终端里敲进第一条命令。

## 0. 前提

- X-HiBer-OS 与 X-HiBer-UART 已可用（本组件不直接触碰 HAL，所有硬件访问
  经由 UART 库的端口实例）；
- 目标端口已在 CubeMX 完成配置（USART 引脚 / 波特率，走 DMA 需生成 DMA
  通道，走 IT 需使能 NVIC）；
- Shell 与 stdio 接管需要 libstdc++（newlib-nano 可用，配套桩见第 6 步）。

## 1. 引入仓库

```bash
git submodule add https://github.com/HiBer2007/X-HiBer-OS-Terminal.git submodules/X-HiBer-OS-Terminal
```

```cmake
add_subdirectory(submodules/X-HiBer-OS)
add_subdirectory(submodules/X-HiBer-UART)

set(XH_TERM_PROFILES "xterm;ansi;vt;wyse" CACHE STRING "")
set(XH_TERM_ENABLE_STDIO ON  CACHE BOOL "")
set(XH_TERM_ENABLE_SHELL ON  CACHE BOOL "")
add_subdirectory(submodules/X-HiBer-OS-Terminal)

target_link_libraries(${PROJECT_NAME} PRIVATE xhiber_term)
```

## 2. 声明端口占用

在**持有该端口的那个 `.cpp`** 里声明（不要放进被多处包含的公共头文件）：

```cpp
#include "xh_term_claim.hpp"

namespace XH::TERM::v1 {
template <> struct PortToken<6> { using Feature = ShellTag; };
XH_TERM_DEFINE_DEED(6, log);
}
```

两行各自的意义：

- `PortToken<6>` 的特化是**类型层**占用声明：同一翻译单元里对 6 号端口
  再特化一次（无论换成 `TerminalTag` 还是重复 `ShellTag`），编译器直接报
  `redefinition of 'PortToken<6>'`；
- `XH_TERM_DEFINE_DEED(6, log)` 落一份**外部链接**的凭据实体
  `PortDeed_log`：任何别的翻译单元或库对同一端口再落凭据，链接器报
  `multiple definition of 'PortDeed_log'`，构建终止。命名空间作用域的
  `const` 默认内部链接、各存一份，宏里的 `extern` 就是为此存在——
  所以这两行缺一不可，也不能用普通 `const` 变量替代。

端口号（模板参数）只用于类型区分；占用身份的运行期对账以凭据里的名字
（此处 `"log"`）为准。用途标签：只挂终端用 `TerminalTag`，要叠 Shell 用
`ShellTag`——整栈声明一次，`ShellManager::Attach` 按同 feature 幂等登记。

## 3. 注册 UART 端口

```cpp
static void *g_uart_log;

void App_Init(void)   /* RTOS 启动前 */
{
  (void)XH_UART_v1_Init();

  XH_UART_PortCfg uart_cfg = {
      .kind     = XH_UART_KIND_USART,
      .instance = &huart6,
      .baud     = 115200u,
      .name     = "log",
  };
  (void)XH_UART_v1_Register(&uart_cfg, &g_uart_log);

  (void)XH_UART_v1_Start();
}
```

端口名 `"log"` 与第 2 步凭据名一致。USB CDC 端口同样可用
（`kind = XH_UART_KIND_USB_CDC_ST`）。

## 4. 控制台任务

```cpp
#include "xh_term.hpp"
#include "xh_shell.hpp"

static XH::TERM::v1::Terminal      *s_term;
static XH::SHELL::v1::ShellManager *s_mgr;

void ConsoleTask(void *arg)
{
  (void)arg;
  XH::TERM::v1::Terminal::Config tcfg;
  tcfg.port      = g_uart_log;
  tcfg.port_name = "log";
  tcfg.profile   = &XH_TERM_Profile_xterm;
  tcfg.feature   = XH_TERM_FEATURE_SHELL;
  if (XH::TERM::v1::Terminal::Attach(tcfg, &s_term) != XH_STATUS_OK) {
    return;
  }
  (void)XH::TERM::v1::Stdio::Attach(*s_term);   /* 接管 printf / cout / cin */

  XH::SHELL::v1::ShellManager::Config scfg;
  scfg.terminal = s_term;
  scfg.prompt   = "xsh> ";
  if (XH::SHELL::v1::ShellManager::Attach(scfg, &s_mgr) != XH_STATUS_OK) {
    return;
  }
  s_mgr->Register({"hello", "colored greeting", CmdHello});
  s_mgr->Register({"echo",  "echo arguments",    CmdEcho});

  for (;;) {
    s_mgr->Pump();
    XH_OS_v1_Delay(5u);
  }
}
```

线程配置建议：优先级取低档（不抢占控制回路），栈给足余量
（iostream 与命令回调都在此栈上运行，建议 ≥ 2048 字节）。

初始化必须发生在**任务上下文**：`Terminal::Write` 的同步语义依赖
RTOS tick，调度器启动前调用会永久等待。同理，必须先
`XH_UART_v1_Start()` 再 Attach。

## 5. 命令回调

```cpp
int CmdHello(XH::SHELL::v1::Shell &sh, int argc, char *const *argv)
{
  (void)argc; (void)argv;
  sh.out() << "hello\r\n";
  return 0;   /* 非 0 回显 "error: <code>" */
}

int CmdEcho(XH::SHELL::v1::Shell &sh, int argc, char *const *argv)
{
  for (int i = 1; i < argc; ++i) {
    sh.out() << argv[i];
    if ((i + 1) < argc) { sh.out() << " "; }
  }
  sh.out() << "\r\n";
  return 0;
}
```

`sh.out()` / `sh.in()` 分别继承 `std::ostream` / `std::istream`，
rdbuf 接在该实例的管道上：命令执行期间的输出归该实例的前后台路由管理，
输入非阻塞（无数据即 EOF）。注册表为 `XH_SHELL_MAX_COMMANDS`（默认 32）
条，同名注册覆盖旧项，表满返回 `FULL`。

回调是普通函数指针；无捕获 lambda 可隐式转换，捕获 lambda 不行。

## 6. 让出旧的写者与读者

终端接管端口后，**一个串口只能有一个写者、一个读者**：

- 原有日志函数改道：

```cpp
void Log(const char *text)
{
  if (s_term != nullptr) {
    (void)s_term->Write(text, (uint32_t)strlen(text), 50u);
    return;
  }
  /* 未接管前的原路径 */
}
```

- 工程里若存在别处 `XH_UART_v1_Read` 同一句柄（例如 UART 收发回环自检），
  在终端接管后让出，否则 Shell 收不到任何输入。

`Terminal::Write` 自带写互斥，且在中断上下文只入环不等待，因此从外设回调
里打日志是安全的，不需要额外加锁。

## 7. 连上 PC

115200-8-N-1 打开对应串口（或 USB CDC 枚举出的虚拟口），回车出现
`xsh> ` 提示符：

```
help            命令表
shells          实例分配
deeds           端口占用与 feature
Ctrl+T          管理 TUI：n 新建 / x 关闭 / 数字切换 / ESC 返回
```

## 8. 常见问题

**命令没有任何反应**——端口上有第二个读者（旧的回环自检没让出），或终端
Attach 发生在 UART `Start()` 之前。

**上电后终端一片安静**——Attach 发生在调度器启动前（`Write` 等待 tick
永久挂起），把初始化挪进任务开头。

**链接报 `undefined reference to 'putwc'`（或 `getwc/ungetwc/swprintf`）**——
newlib-nano 缺宽字符 stdio，保持 `XH_TERM_NEWLIB_WCHAR_STUBS=ON`（默认），
桩只在链接期补位，不会被真正执行。

**编译 / 链接在占用声明上撞了**——这正是防线在工作：同翻译单元重复声明
报 `redefinition of 'PortToken<N>'`；跨翻译单元对同端口再声明报
`multiple definition of 'PortDeed_<名>'`；运行期两个消费者绑同一句柄，
`Attach` 返回 `BUSY`。检查这条端口到底归谁，把声明合并到持有者那一份。

**想要纯终端、不要 Shell**——`XH_TERM_ENABLE_SHELL=OFF`，声明处用
`TerminalTag`、`tcfg.feature = XH_TERM_FEATURE_TERM`；Shell 相关源文件
不进构建。

**多终端 / 多物理串口**——当前版本管理器为程序级单例（一组会话对应一个
物理终端）；多端口时按「一个端口一个凭据」分别声明，Shell 只挂其中一条。
