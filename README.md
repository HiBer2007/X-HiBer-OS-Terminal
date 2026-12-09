# X-HiBer-OS-Terminal

MCU 上的终端（Terminal）与 Shell 组件。给一块板子接上串口，就得到一个支持彩色、
光标控制、命令解析与多会话管理的交互控制台；不用时，未选中的协议、stdio 接管、
Shell 本体一律不进构建。

面向 STM32F4 + FreeRTOS（CMSIS-RTOS V2）工程，依赖 X-HiBer-OS 与 X-HiBer-UART。

## 组成

```
L0 端口占用保护   1/3 复用在编译期、链接期、运行期三处拦截
L1 Terminal       TTL 控制、协议 profile、stdio 与 iostream 接管
L2 Shell          C++ 流式命令管道、多会话、管理 TUI
L3 集成           SWDVars 命令族、Telemetry 传输适配器（目标存在才编译）
```

### L1 Terminal

绑定一个 X-HiBer-UART 端口实例，提供：

- `Write` / `WriteStr` / `Read`：同步语义的写入（入环后等待发完），非阻塞读取；
- `Clear` / `Home` / `MoveTo` / `Color` / `Attr` / `ClearLine` / `AltScreen` / `Cursor`：
  经所选协议 profile 编码为转义序列；
- `SetProfile`：运行期切换协议；
- `Stdio::Attach(Terminal&)` / `Stdio::Detach()`：一次调用接管 `printf`/`scanf`
  与 `cout`/`cerr`/`cin`，还原时恢复原 rdbuf。

协议 profile 在编译期按 `XH_TERM_PROFILES` 选择，未选中的源文件不参与构建：

| profile | 定位 | 能力 |
|---|---|---|
| `xterm` | Unix / X11（默认） | 8 色 SGR、属性、CSI 定位与清行、1049 备用屏幕、光标显隐 |
| `ansi` | ECMA-48 基础子集 | 8 色 SGR、属性、定位与清行；无备用屏幕/光标显隐 |
| `vt` | DEC VT 系列（VT220 公共子集） | DEC 的 EL/ED/CUP 语义；无备用屏幕/光标显隐 |
| `wyse` | Wyse 系列（WY-60 公共子集） | 保守交叉集；不确定的序列不发，由调用方降级 |

某个 profile 不支持某控制时，对应编码函数返回 0，Terminal 静默丢弃该控制——
不会因为终端型号差异打出乱码。

### L2 Shell

```cpp
XH::SHELL::v1::ShellManager::Config cfg;
cfg.terminal = term;              // 已 Attach 的 Terminal
cfg.prompt   = "xsh> ";
XH::SHELL::v1::ShellManager *mgr = nullptr;
XH::SHELL::v1::ShellManager::Attach(cfg, &mgr);

mgr->Register({"hello", "colored greeting", CmdHello});
// 任务里以 5 ms 周期泵：mgr->Pump();
```

命令签名 `int fn(Shell&, int argc, char *const *argv)`，返回非 0 会打印错误码。
命令内可把 `sh.out()` 当成 `std::cout`、`sh.in()` 当成 `std::cin` 使用——两者分别
派生自 `std::ostream` / `std::istream`，rdbuf 接到该实例的管道上。

多实例（tmux 风格）：一个物理终端上并存多个实例，快捷键（默认 `Ctrl+T`）进入
管理 TUI：

```
n: 新建   x: 关闭   <数字>: 切换   ESC/Enter: 返回
```

只有前台实例接收输入；后台实例的输出进背板缓冲，切到前台时刷出。
泵在任何实例数下都持续读端口；行缓冲与输入环满时丢弃字节并计入 `dropped`，
绝不阻塞泵。

内存护栏：实例池固定 `XH_SHELL_MAX_INSTANCES`（默认 8），流对象分配失败或池满时
`Create` 返回 `NO_MEM`，并在 TUI 状态行给出原因，不做无界分配。

### L3 集成

链到 `xhiber_swdvars` 时自动注册 `swd list|get|set`（写回仅限 `XH_SWD_FLAG_WRITABLE`）；
链到 `xhiber_telemetry` 时注册 `telemetry on|off|stats`，并提供把遥测帧直接写进终端的
`Transport` 实现。目标不存在则对应源文件不编译。

## 端口占用保护

同一个 UART 被两套东西同时使用，表现是“偶发乱码/命令没反应”，极难定位。
本组件要求占用者在自己的翻译单元里声明用途，三层拦截：

**① 类型层（编译期）** —— 特化 `PortToken<N>` 即声明占用：

```cpp
namespace XH::TERM::v1 {
template <> struct PortToken<6> { using Feature = ShellTag; };
XH_TERM_DEFINE_DEED(6, log);      // 唯一名凭据（外部链接）
}
```

同一翻译单元对同一端口再写一次 `PortToken<N>` 特化，编译器直接报
`redefinition of 'PortToken<6>'`。

**② 实体层（链接期）** —— `XH_TERM_DEFINE_DEED` 落一个外部链接的凭据实体，
符号名为 `PortDeed_<端口名>`。不同翻译单元对同一端口各持一份凭据时，链接器报
`multiple definition of 'PortDeed_log'`，构建终止。覆盖 `.o` 与静态库成员。

> 凭据必须是**外部链接**：命名空间作用域的 `const` 对象默认内部链接，各 TU 各存
> 一份，链接器根本看不到冲突。`XH_TERM_DEFINE_DEED` 负责补上 `extern`。

**③ 运行期兜底** —— `Terminal::Attach` / `ShellManager::Attach` 绑定时登记
`{端口名, feature}`；同端口已被另一 feature 占用则返回 `BUSY`。用于命名违反约定
的漏网情形。

用途只有一个：`XH_TERM_FEATURE_TERM`（1，纯终端）或 `XH_TERM_FEATURE_SHELL`
（3，终端之上再叠 Shell）。**Shell 是架在 Terminal 之上的同一份占用**，因此整栈
只声明一次用途；真正的 1/3 复用（两个独立消费者抢同一个口）仍会被拒。

## 构建

```cmake
set(XH_TERM_PROFILES "xterm;ansi;vt;wyse" CACHE STRING "")
set(XH_TERM_ENABLE_STDIO ON  CACHE BOOL "")
set(XH_TERM_ENABLE_SHELL ON  CACHE BOOL "")
add_subdirectory(submodules/X-HiBer-OS-Terminal)
target_link_libraries(app PRIVATE xhiber_term)
```

| 变量 | 默认 | 说明 |
|---|---|---|
| `XH_TERM_PROFILES` | `xterm` | 要编译的协议 profile 列表 |
| `XH_TERM_ENABLE_STDIO` | `OFF` | 编入 `printf`/`iostream` 接管单元 |
| `XH_TERM_ENABLE_SHELL` | `OFF` | 编入 Shell |
| `XH_TERM_NEWLIB_WCHAR_STUBS` | `ON` | 补 newlib-nano 缺失的 `getwc/putwc/ungetwc/swprintf` |
| `XH_TERM_LIB_TYPE` | `STATIC` | `STATIC` 或 `OBJECT` |

newlib-nano 不含宽字符 stdio 函数，而链接 libstdc++ 的 iostream 会带入
`stdio_sync_filebuf<wchar_t>`（`wcout`/`wcin` 的实现）引用它们。该选项提供强定义
桩并强制抽取；换成全量 newlib 时置 `OFF`。

## 使用要点

- **先 `XH_UART_v1_Start()`，再 Attach**：终端所有输出都走 UART 端口，启动前写入
  无处可去。
- **在任务上下文 Attach**：写入的超时依赖 RTOS tick，调度器启动前调用会卡死；
  推荐在专用任务开头初始化，再循环 `Pump()`。
- **一个串口一个写者**：接管后把原来的日志/自检输出也改走 Terminal
  （`term->Write`），不要与 HAL 直接写并存。`Terminal::Write` 自带写互斥，
  且中断上下文只入环不等待，因此从外设回调里打日志也是安全的。
- **读之前库会 Poll**：`Terminal::Read` 先推进 UART 库状态机，DMA/空闲中断后端
  才能拿到字节。

## 目录

```
include/xh_term.h           C 可用层：占用登记、profile 表、颜色与属性枚举
include/xh_term.hpp         Terminal 与 Stdio（C++）
include/xh_term_claim.hpp   PortToken / PortDeed 占用凭据系统
include/xh_shell.hpp        Shell 与 ShellManager（C++，无 C 层）
src/module/                 实现
src/profiles/               四个协议 profile（按需编译）
src/bsp/                    newlib-nano 宽字符桩
src/integration/            SWDVars / Telemetry 命令与传输适配器
```

## 许可

LGPL-3.0-or-later，见 `LICENSE`。
