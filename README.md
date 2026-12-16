# X-HiBer-OS-Terminal

MCU 终端与 Shell 组件：把一个 X-HiBer-UART 端口变成面向 PC 的交互控制台——
TTL 转义控制、命令解析、多会话管理，以及 `printf` / `cout` 的整流接管。
所有能力按需编译：未选中的协议 profile、stdio 接管、Shell 本体不进构建。

- **TTL 控制**：清屏 / 光标定位 / 8 色与属性 / 清行 / 备用屏幕 / 光标显隐，
  全部经当前协议 profile 编码，调用方不接触转义序列细节；
- **协议 profile 按需编译**：`xterm`（Unix/X11，默认）、`ansi`、`vt`
  （DEC VT220 公共子集）、`wyse`（WY-60 公共子集）；profile 不支持的控制
  静默丢弃，不会向异构终端发出乱码；
- **stdio 与 iostream 一函数接管**：`Stdio::Attach()` 同时重定向
  `_write/_read` 与 `cout/cerr/cin` 的 rdbuf，`Detach()` 完整还原；
- **Shell（仅 C++）**：命令回调签名 `int fn(Shell&, int argc, char *const *argv)`，
  命令内 `sh.out()` / `sh.in()` 分别以 `std::ostream` / `std::istream` 形态工作；
  一个物理终端上多会话并存（tmux/screen 风格），快捷键进入管理 TUI 完成
  新建 / 关闭 / 切换；
- **端口占用三层防线**：同一 UART 被「终端」与「Shell」之外的路径、或被
  两个独立消费者复用，在编译期、链接期、运行期各有一道拦截；
- **集成钩子目标存在才编译**：链到 SWDVars 即获得 `swd` 命令族，链到
  Telemetry 即获得终端传输适配器与 `telemetry` 命令。

Shell 层仅提供 C++ 接口（依赖继承与 streambuf）；`xh_term.h` 的占用登记
与协议表为 C 可用层。

## 依赖与集成

依赖：X-HiBer-OS、X-HiBer-UART（先于本库 `add_subdirectory`）。
硬件访问全部经由 X-HiBer-UART 的端口实例，本库不直接触碰 HAL。

```bash
git submodule add https://github.com/HiBer2007/X-HiBer-OS-Terminal.git submodules/X-HiBer-OS-Terminal
```

```cmake
add_subdirectory(submodules/X-HiBer-OS)
add_subdirectory(submodules/X-HiBer-UART)

set(XH_TERM_PROFILES "xterm;ansi;vt;wyse" CACHE STRING "TTL profiles to compile")
set(XH_TERM_ENABLE_STDIO ON CACHE BOOL "")
set(XH_TERM_ENABLE_SHELL ON CACHE BOOL "")
add_subdirectory(submodules/X-HiBer-OS-Terminal)

target_link_libraries(app PRIVATE xhiber_term)   # 别名 XH::term
```

### CMake 缓存变量

| 变量 | 类型 | 默认 | 说明 |
| --- | --- | --- | --- |
| `XH_TERM_LIB_TYPE` | STRING | `STATIC` | `STATIC` 或 `OBJECT` |
| `XH_TERM_PROFILES` | STRING | `xterm` | 参与编译的协议 profile 列表（分号分隔），可取 `xterm` / `ansi` / `vt` / `wyse`；未知项 `FATAL_ERROR` |
| `XH_TERM_ENABLE_STDIO` | BOOL | `OFF` | 编入 `_write/_read` 与 iostream 接管单元 |
| `XH_TERM_ENABLE_SHELL` | BOOL | `OFF` | 编入 Shell 组件 |
| `XH_TERM_NEWLIB_WCHAR_STUBS` | BOOL | `ON` | 补齐 newlib-nano 缺失的宽字符 stdio（见「行为与约束」） |

宿主工程若提供 `stm32cubemx` 接口目标，本库自动 PRIVATE 继承其头文件路径
与编译宏。编译标准 C23 / C++17，`-Wall -Wextra`。

## 快速上手

完整五步：声明占用 → 注册端口 → 绑定终端 → 拉起 Shell → 周期泵。
关键顺序约束：`XH_UART_v1_Start()` 之后、且在**任务上下文**里初始化
（写入的超时依赖 RTOS tick，调度器启动前调用会挂起调用线程）。

```cpp
#include "xh_term.hpp"
#include "xh_term_claim.hpp"
#include "xh_shell.hpp"

/* ① 端口占用声明：写在持有该端口的 .cpp 里（三行，缺一不可）
 *    PortToken<6> 的特化即类型层占用；XH_TERM_DEFINE_DEED 落一份
 *    外部链接凭据，跨翻译单元撞名即链接失败。 */
namespace XH::TERM::v1 {
template <> struct PortToken<6> { using Feature = ShellTag; };
XH_TERM_DEFINE_DEED(6, log);
}

static XH::TERM::v1::Terminal   *s_term;
static XH::SHELL::v1::ShellManager *s_mgr;

void ConsoleTask(void *arg)
{
  (void)arg;
  /* ② 端口已由 X-HiBer-UART 注册为 "log"（g_uart_log 为其句柄） */

  /* ③ 绑定终端：feature 声明整栈用途（只挂终端用 TERM；要叠 Shell 用 SHELL） */
  XH::TERM::v1::Terminal::Config tcfg;
  tcfg.port      = g_uart_log;
  tcfg.port_name = "log";
  tcfg.profile   = &XH_TERM_Profile_xterm;
  tcfg.feature   = XH_TERM_FEATURE_SHELL;
  if (XH::TERM::v1::Terminal::Attach(tcfg, &s_term) != XH_STATUS_OK) {
    return;
  }
  (void)XH::TERM::v1::Stdio::Attach(*s_term);   /* 需要时才调用 */

  /* ④ Shell：Attach 内部创建首个实例并注册内建命令 */
  XH::SHELL::v1::ShellManager::Config scfg;
  scfg.terminal = s_term;
  scfg.prompt   = "xsh> ";
  if (XH::SHELL::v1::ShellManager::Attach(scfg, &s_mgr) != XH_STATUS_OK) {
    return;
  }
  s_mgr->Register({"hello", "colored greeting", CmdHello});

  /* ⑤ 泵：多会话下与实例数无关，必须周期调用 */
  for (;;) {
    s_mgr->Pump();
    XH_OS_v1_Delay(5u);
  }
}
```

命令回调与流的使用：

```cpp
int CmdHello(XH::SHELL::v1::Shell &sh, int argc, char *const *argv)
{
  (void)argc; (void)argv;
  sh.out() << "hello\r\n";          /* std::ostream 派生流 */
  return 0;                          /* 非 0 会回显 "error: <code>" */
}
```

## 配置参考

### `XH::TERM::v1::Terminal::Config`

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `port` | `void *` | 必填：X-HiBer-UART 端口实例句柄 |
| `port_name` | `const char *` | 必填：占用名，与凭据名一致 |
| `profile` | `const XH_TERM_ProfileOps *` | 协议表；`nullptr` = `xterm`；运行期可用 `Terminal::SetProfile()` 切换 |
| `feature` | `uint8_t` | 整栈用途：`XH_TERM_FEATURE_TERM`（纯终端）或 `XH_TERM_FEATURE_SHELL`（终端 + Shell）；其它值按 `TERM` 处理 |

### `XH::SHELL::v1::ShellManager::Config`

| 字段 | 类型 | 默认 | 说明 |
| --- | --- | --- | --- |
| `terminal` | `Terminal *` | — | 必填：已 Attach 的终端 |
| `prompt` | `const char *` | `"xsh> "` | 提示符 |
| `hotkey` | `uint8_t` | `0x14`（Ctrl+T） | 进入管理 TUI 的快捷键 |

### `XH::SHELL::v1::Command`

| 字段 | 说明 |
| --- | --- |
| `name` | 命令名（区分大小写；与已注册项同名时覆盖旧项） |
| `help` | 单行帮助，`help` 命令列出 |
| `fn` | `int fn(Shell&, int argc, char *const *argv)`；返回非 0 回显错误码 |

### 容量常量（编译期，可 `-D` 覆盖）

| 宏 | 默认 | 说明 |
| --- | --- | --- |
| `XH_SHELL_MAX_INSTANCES` | 8 | 实例池上限；池满后 `Create` 返回 `NO_MEM` |
| `XH_SHELL_MAX_COMMANDS` | 32 | 命令表上限；满时 `Register` 返回 `FULL` |
| `XH_SHELL_LINE_MAX` | 128 | 行缓冲字节；行满后多余字符丢弃并计数 |
| `XH_SHELL_ARGS_MAX` | 8 | argv 上限（含命令名） |
| `XH_SHELL_INPUT_RING` | 64 | 每实例输入环 |
| `XH_SHELL_BACKLOG` | 128 | 后台实例背板缓冲 |
| `XH_SHELL_NAME_MAX` | 12 | 实例名 |
| `XH_TERM_MAX_PORTS` | 2 | 终端实例池 |
| `XH_TERM_MAX_BINDINGS` | 4 | 运行期占用登记表 |

## 行为与约束

### 端口占用保护（三层防线）

同一 UART 出现两个独立消费者时，字节流互相踩踏，表现是偶发乱码与命令
无响应，极难定位。本组件要求占用者在持有端口的翻译单元里显式声明：

```cpp
namespace XH::TERM::v1 {
template <> struct PortToken<6> { using Feature = ShellTag; };  // ① 类型层
XH_TERM_DEFINE_DEED(6, log);                                    // ② 实体层
}
```

| 层 | 拦截场景 | 报错形态 |
| --- | --- | --- |
| ① 类型层 | 同一翻译单元对同端口重复声明（任一 feature） | 编译错误：`redefinition of 'PortToken<6>'` |
| ② 实体层 | 跨翻译单元 / 跨库对同端口再次声明 | 链接错误：`multiple definition of 'PortDeed_log'`，构建终止 |
| ③ 运行期 | 命名违反约定漏过 ①②，或两个消费者绑定同一句柄 | `Attach` 返回 `XH_STATUS_BUSY` |

关于 ②：C++ 命名空间作用域的 `const` 对象默认**内部链接**，各翻译单元各存
一份，链接器根本看不到冲突；`XH_TERM_DEFINE_DEED` 展开为 `extern` 声明 +
定义，凭据实体因此全局唯一、同名即撞。凭据符号名按端口约定
（`PortDeed_<端口名>`），同一端口的两个占用者必然撞名。

关于 feature：`TERM`（1）表示纯终端；`SHELL`（3）表示终端之上再叠 Shell。
**Shell 是架在 Terminal 之上的同一份占用**——整栈只声明一次用途，
`ShellManager::Attach` 按同 feature 幂等登记；而「纯终端 + 另一处独立
Shell」这类真正的双消费者复用会被 ③ 以 `BUSY` 拒绝。

### 初始化顺序

- 先 `XH_UART_v1_Start()` 再 Attach：终端输出全部经由 UART 端口，
  端口未启动时写入无处可去；
- 在任务上下文 Attach：`Write` 的同步语义依赖 RTOS tick，调度器未启动时
  调用会永久等待；推荐在专用任务开头初始化，随后进入 `Pump()` 循环；
- **一个串口一个写者**：终端接管端口后，工程内原有的日志 / 自检输出应一并
  改走 `Terminal::Write`，不要与 HAL 直接写并存；同样，端口上的读者也必须
  唯一（旧的收发回环自检会让 Shell 收不到输入）。

### 读写语义

- `Terminal::Write(data, len, timeout_ms)`：**同步语义**——数据入 UART 库
  发送环后等待排空再返回（库的发送是异步的，不等待则下一段可能覆盖在途
  数据）。内部经写互斥串行化，多任务并发输出安全。
- **中断上下文安全**：`Write` 检测到 IPSR 非零时只做入环、不取互斥、不等待，
  由发送完成中断接力送出；因此外设回调里打日志不会死锁控制台。
- `Terminal::Read(buf, cap)`：非阻塞；先推进 UART 库的软件状态机
  （DMA / IDLE 后端靠 Poll 把字节搬进接收环），再取走当前可用字节。
- `Stdio::Attach()` 后 `_write` / `_read` 路由到当前终端，
  `printf` / `cout` / `cin` 全部落到串口；`Detach()` 恢复原 rdbuf。

### 多会话与内存护栏

- 一个管理器绑定一个物理终端；实例池静态、流对象按需从堆分配，
  **分配失败即拒绝创建**（`Create` 返回 `NO_MEM`，TUI 状态行给出原因），
  绝不做无界分配；
- 只有前台实例接收输入；后台实例输出进背板缓冲，切前台时刷出；
- `Pump()` 在任何实例数下持续读端口：行缓冲满则丢弃多余字符并计入
  `dropped`，输入环满同样丢弃计数——泵永不阻塞；
- 管理快捷键进入 TUI：`n` 新建 / `x` 关闭前台 / 数字切换 / `ESC` 或回车
  返回；`x` 拒绝关闭最后一个实例；
- 当前版本管理器为程序级单例，即一个物理终端一组会话。

### 协议降级

某个 profile 不支持某控制（如 `ansi`/`vt`/`wyse` 无备用屏幕）时，对应编码
函数返回 0，`Terminal` 静默丢弃该控制。调用方无需按终端型号写分支。

### newlib-nano 宽字符桩

链接 libstdc++ 的 iostream 时，`wcout` / `wcin` 的实现
（`stdio_sync_filebuf<wchar_t>`）引用 `getwc` / `putwc` / `ungetwc` /
`swprintf`，而 newlib-**nano** 不含这些函数，链接失败。桩以强定义补齐
并经 `-Wl,-u` 强制抽取（弱符号不会被链接器从静态库抽出，无效）；
本工程不使用宽字符流，桩不会真正执行。换用全量 newlib 时置
`XH_TERM_NEWLIB_WCHAR_STUBS=OFF`。

## 内建命令

| 命令 | 说明 |
| --- | --- |
| `help` | 列出全部命令与单行帮助 |
| `clear` | 清屏并归位 |
| `shells` | 实例分配：池占用、前台标记、各实例丢弃计数 |
| `deeds` | 端口占用：登记名、feature、实例池水位 |
| `exit` | 关闭当前实例（最后一个不可关） |

链到 `xhiber_swdvars` 时追加 `swd list / get <名> / set <名> <值>`
（写回仅限 `XH_SWD_FLAG_WRITABLE` 条目）；链到 `xhiber_telemetry` 时追加
`telemetry on / off / stats` 与把遥测帧写进终端的 `Transport` 实现。
两者要求 `XH_TERM_ENABLE_SHELL=ON`，对应源文件仅在目标存在时编译。

## 文档

| 文档 | 内容 |
| --- | --- |
| [docs/quickstart.md](docs/quickstart.md) | 从建仓依赖到敲进第一条命令的完整接线流程 |

## 资源开销

占用随选项组合差异极大，按构成评估：纯 Terminal + 单 profile 不引入
libstdc++；`XH_TERM_ENABLE_STDIO`（iostream 接管）与 Shell 会拉入
libstdc++ 的流与 locale 基础设施，为 FLASH 的主要增量；`XH_TERM_PROFILES`
每多编入一个 profile 增加一张转义编码表（量级为数百字节）。SRAM 主体为
实例池与缓冲常量（见「配置参考」），可按需下调。

## 版本

`0.1.0`（`XH_TERM_v1_Version()`）。

## 许可

本项目采用 **OH IT'S HiBer'S SHIT 私有许可证（OIHS）版本 1.1**。OIHS 是私有、源码可用的许可证，不是开源许可证，不向公众授予使用许可。

除 OIHS 1.1 明确允许的情形外，任何使用均须取得单独的书面 OIHS-UAL；商业使用须取得明确允许商业使用的 UAL。官方发布的二进制发行文件可无需 UAL 用于非商业用途。贡献受 OIHS-CLA 管辖（参见 https://github.com/HiBer2007/OIHS）。

- 英文正式文本：[LICENSE](LICENSE)
- 中文译本：[LICENSE.CN](LICENSE.CN)

SPDX-License-Identifier: LicenseRef-OIHS-1.1
