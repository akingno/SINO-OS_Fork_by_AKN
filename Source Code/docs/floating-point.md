# Ring 3 浮点与计算器

在 pvsh 输入 `help calc` 查看语法。含星号的式子用单引号包住。

```text
calc '2*(3+0.5)'
7
calc 'sqrt(2)'
1.4142135623731
calc 0.1+0.2
0.3
calc '2^3^2'
512
calc '2+*3'
calc: column 3: expected number
```

支持十进制、科学计数法、pi、括号、一元正负号及二元 + - * / ^。乘方右结合，优先于一元负号。多个参数间补一个空格，错误列从合并后表达式的第一个字节算起，首列为 1。表达式最多 1023 字节，递归深度限制为 24 层，语法或字面量范围错误返回 2。计算结果默认显示 15 位有效数字，末尾无意义的零省略。默认屏蔽异常，计算 1/0 得到 Infinity，0/0 得到 NaN。

## SDK

在 C++17 用户程序中按需包含 `decimal.h` 和 `math_x87.h`。无需额外链接库。

```cpp
#include "decimal.h"
#include "math_x87.h"

double x;
char text[32];
using pavonis::decimal::Status;
if (pavonis::decimal::parse("2.5e-1", x) == Status::Ok) {
  double y = pavonis::math::sqrt(x);
  pavonis::decimal::format(y, text, sizeof text);  // "0.5"
}
```

- `pavonis::decimal::parse(const char* text, double& result, const char** end=nullptr)` 接受 NUL 结尾的十进制数、Infinity、NaN 和可选符号。不跳过空白。提供 end 时可读取前缀，成功后指向未消费部分。Invalid 不修改结果，Overflow 写入带符号无穷，Underflow 表示非零值舍入为带符号零。可表示的次正规值返回 Ok。
- `pavonis::decimal::format(const double& value, char* out, u32 capacity, int precision=0)` 的容量包括 NUL，32 字节足够。0 选择可往返的最短有效数字，1–17 指定有效位上限。十进制阶数小于 -6 或至少 21 使用科学计数法。保留 -0，NaN 不保留符号或载荷。缓冲不足返回 NoSpace，参数非法返回 Invalid，均不写缓冲。
- 双向转换使用整数，遇到正中间时取偶数。读入保留前 800 位有效数字及后续非零标志，覆盖 binary64 所有相邻中点。输出跟踪到上下中点的精确距离，处理二次幂两侧的非对称间隔。使用默认 16 KiB 线程栈，调用者若主动缩小栈需计入打印约 2.7 KiB 的工作空间。
- `pavonis::math` 提供 pi、sqrt、sin、cos、tan、asin、acos、atan、atan2(y,x)、exp、exp2、log、log2、log10、pow。角度单位为弧度，log 为自然对数，calc 也接受 ln。函数使用 x87，未承诺超越函数的最后一位正确舍入。硬件内部 π 精度有限，接近零点时相对误差可能很大，例如 sin(pi)。sin、cos、tan 对绝对值至少 2^63 的输入返回 NaN。

## 线程

启动要求 x87。新线程的 8 个物理寄存器清零且标为空，控制字 0x027f，按 53 位有效位和最近偶数舍入计算，指数范围仍可宽于 double。long double 的基本运算也受此精度控制。首次使用由 #NM 开启，之后调度器切出时保存并清空，切入时恢复。自行解除异常屏蔽可能引发 #MF 并结束当前进程。SSE 寄存器指令仍触发 #UD。详见 [OS 接口](os-interface.md) 和 [选测指南](../tests/TESTING.md)。
