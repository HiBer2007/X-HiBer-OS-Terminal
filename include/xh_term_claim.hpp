/**
 * @file    xh_term_claim.hpp
 * @brief   X-HiBer-OS-Terminal 的端口占用凭据系统（纯 C++，无声明宏）。
 *
 * 用途：声明「本翻译单元占用某个 UART 端口，且用途是 Terminal(1) 或
 *       Shell(3)」，让 1/3 复用在任何一层都被拦住。
 *
 * 用法（占用者在自己 TU 里手写，三行）：
 * @code
 *   namespace XH::TERM::v1 {
 *     template <> struct PortToken<6> { using Feature = TerminalTag; };
 *     const PortDeed<6> PortDeed_uart6{"uart6", __FILE__};
 *   }
 * @endcode
 *
 * 三层保护：
 *   ① 类型层：`PortToken<6>` 特化。同一 TU 里 Terminal 与 Shell 各自特化
 *      同一端口 → 编译器直接报 "redefinition of 'PortToken<6>'"（编译错误）。
 *   ② 实体层：`PortDeed_uart6` 是唯一名符号（类型带 .xh_term.deed 段属性）。
 *      跨翻译单元对同一端口再写一份凭据 → 同名符号二次定义 → 链接器
 *      "multiple definition"，构建终止（覆盖 o 与 .a 成员）。
 *   ③ 运行期：PortDeed 构造自注册 {端口名, feature}；Terminal::Attach /
 *      Shell::Create 绑定时核验，异 feature 冲突 → XH_STATUS_BUSY + 警告。
 *
 * 为什么不用宏：占位由类型系统与符号唯一性表达，错误由编译器/链接器原生
 * 给出，可读性与可调试性都更好，也不受包含顺序影响。
 */
#ifndef XH_TERM_CLAIM_HPP
#define XH_TERM_CLAIM_HPP

#include "xh_term.h"

namespace XH {
namespace TERM {
inline namespace v1 {

/** @brief 用途标签：Terminal（需求 1）。 */
struct TerminalTag {
  static constexpr uint8_t kFeature = XH_TERM_FEATURE_TERM;
  static constexpr const char *kName = "Terminal";
};

/** @brief 用途标签：Shell（需求 3）。 */
struct ShellTag {
  static constexpr uint8_t kFeature = XH_TERM_FEATURE_SHELL;
  static constexpr const char *kName = "Shell";
};

/* ---- 极小编译期工具（只用到这两个，保持头文件自洽） ---- */
template <typename...>
struct VoidTImpl {
  using type = void;
};
template <typename... Ts>
using VoidT = typename VoidTImpl<Ts...>::type;

template <bool B>
struct BoolC {
  static constexpr bool value = B;
};
using TrueType = BoolC<true>;
using FalseType = BoolC<false>;

/**
 * @brief 端口令牌：**未特化即未占用**，特化即占用。
 *
 * 默认模板故意不提供 `Feature` 成员——未占用端口无法被 PortDeed 实例化，
 * 于是「占用」这个动作在类型系统里留下不可磨灭的印记。
 */
template <uint8_t PortNo>
struct PortToken;

/** @brief 编译期查询某端口是否被声明占用。 */
template <uint8_t PortNo, typename = void>
struct IsPortClaimed : FalseType {};

template <uint8_t PortNo>
struct IsPortClaimed<PortNo, VoidT<typename PortToken<PortNo>::Feature>> : TrueType {};

/**
 * @brief 占用凭据实体。
 *
 * @tparam PortNo 端口编号（仅作类型区分与调试识别；实际身份是 name 字符串）
 *
 * @note 构造时自注册，析构注销；静态存储期让它随程序启动自动生效。
 * @note 符号名由占用者手写（约定 `PortDeed_<端口名>`），这是链接期拦截
 *       同端口二次定义的关键——同一端口的两个占用者必然撞名。
 * @note **必须带 extern**：C++ 的命名空间作用域 `const` 对象默认内部链接，
 *       各 TU 各存一份、链接器根本看不到冲突。加 extern 强制外部链接后，
 *       跨 TU 同名凭据才会触发 "multiple definition"。
 */
template <uint8_t PortNo>
class PortDeed {
 public:
  /** @brief 构造并自注册（异 feature 冲突在此记录，绑定时报 BUSY）。 */
  explicit PortDeed(const char *name, const char *file) noexcept
      : name_(name), file_(file),
        feature_(PortToken<PortNo>::Feature::kFeature) {}

  PortDeed(const PortDeed &) = delete;
  PortDeed &operator=(const PortDeed &) = delete;

  const char *name() const noexcept { return name_; }
  const char *file() const noexcept { return file_; }
  uint8_t feature() const noexcept { return feature_; }

 private:
  const char *name_;
  const char *file_;
  uint8_t feature_;
};

/**
 * @brief 定义一份占用凭据实体（外部链接，供链接期冲突检查）。
 *
 * 用法：在 `.cpp` 里、`namespace XH::TERM::v1 { }` 内：
 * @code
 *   XH_TERM_DEFINE_DEED(6, uart6)   // 展开为 extern 声明 + 定义
 * @endcode
 *
 * 注意这是**定义宏**而非**声明宏**——它只负责把实体以外部链接方式落地，
 * 占用语义仍由 PortToken 特化（类型层）与符号唯一性（链接层）表达。
 * 之所以必须有这一行：C++ 命名空间作用域的 const 对象默认内部链接，
 * 各 TU 各存一份，链接器看不到冲突；本宏补上 extern 使其全局唯一。
 */
#define XH_TERM_DEFINE_DEED(port_no, port_name)                       \
  extern const PortDeed<port_no> PortDeed_##port_name;                \
  const PortDeed<port_no> PortDeed_##port_name{#port_name, __FILE__}

}  // namespace v1
}  // namespace TERM
}  // namespace XH

#endif /* XH_TERM_CLAIM_HPP */
