# Lab5：系统调用与异常返回的双重 GDB 调试

## 一、对象、环境与操作方式

本次以 hello 中的 getpid 为对象，观察用户 ecall、内核处理和 sret 返回。三个终端分别运行 make debug、guest GDB 和 host GDB。guest 使用当前终端由 make gdb 启动的 SiFive GDB 10.1，host 使用 Ubuntu GDB 15.1，模拟器为独立构建的 QEMU 8.2.2 调试版本，固件为 OpenSBI v1.3.1。虚拟机为单 hart、128 MiB 内存。

终端 A 指定现有调试版 QEMU 启动内核；终端 B 连接 1234 端口，加载 `bin/kernel` 和 `obj/__user_hello.out`。先让 B 命中目标用户 ecall，再由 C 使用 `sudo gdb -p <PID>` 附加 QEMU。这一顺序使初始远程连接不受 host 暂停影响。宿主附加权限通过 sudo 获得，没有调整系统 ptrace 策略。

复现命令集中在[精简操作指南](../Lab5_双GDB调试实验指导.md)和[TXT 速查](../Lab5_双GDB调试实验指导.txt)。两份文件使用同一组命令和终端顺序，包含当前 GDB 10.1 必需的会话设置。当前 hello 已构建，不需要重复构建或改变 Makefile。

## 二、用户 ecall 与内核处理

用户库的第 16 行内联汇编被展开到多个位置，断点命令为：

```gdb
thbreak user/libs/syscall.c:16 if $a0 == 18
```

条件选中 SYS_getpid，临时硬件断点在命中后自动删除。终端 B 的实际输出为：

```text
=> 0x800092 <sys_getpid+12>: ecall
a0             0x12     18
```

在执行前保存 `$retpc = $pc + 4`，并在 `kern/trap/trapentry.S:127` 设置条件为 `$sepc == $retpc` 的 sret 断点。这样，返回位置始终关联到本次请求，而不依赖其他构建中的固定地址。

host 在 `trans_ecall` 停下，读取到：

```c
static bool trans_ecall(DisasContext *ctx, arg_ecall *a)
{
    generate_exception(ctx, RISCV_EXCP_U_ECALL);
    return true;
}
```

这里生成异常处理代码。生成代码运行后，QEMU 的异常交付路径按特权级和委托状态更新模拟 CPU，控制流进入 ucore。guest 单步后停在 `__alltraps` 的 SAVE_ALL，继续执行后命中目标 sret：

```text
Hardware assisted breakpoint 2 at 0xffffffffc0200dae
127         sret
a0             0x2      2
sepc           0x800096 8388758
```

ucore 的异常分发将 epc 增加 4，getpid 处理取得当前进程 PID 并写回 a0。因而 a0 从调用号 18 变为结果 2，sepc 从 ecall 的 `0x800092` 变为后继地址 `0x800096`。终端 B 的完整转写见[用户与内核调试记录](evidence/manual-debug-20261206/terminal-b.txt)。

## 三、sret 翻译、执行与返回

guest 停在 sret 后，host 中断 QEMU 并设置 `trans_sret` 临时断点，再由 guest 单步。翻译源码中包含：

```c
decode_save_opc(ctx);
translator_io_start(&ctx->base);
gen_helper_sret(cpu_pc, tcg_env);
exit_tb(ctx);
```

`gen_helper_sret` 生成 helper 调用，`exit_tb` 生成退出当前翻译块的操作。host 随后在 helper_sret 停下，并执行：

```gdb
set $env = env
p $env->priv
finish
p $env->priv
```

两次输出分别为 1 和 0，对应 S 态和 U 态。finish 后本机停在 cpu_exec_setjmp 附近；继续 QEMU 后，guest 得到：

```text
pc             0x800096 0x800096 <sys_getpid+16>
a0             0x2      2
```

特权级变化和用户 PC 相互对应，说明同一次系统调用已返回用户后继指令。guest 执行 detach 后，hello 继续输出 `I am process 2.`、`hello pass.`，所有用户进程退出，空闲页数为 `before=31553 after=31553`，最终输出 `init check memory pass.`；host 报告 QEMU 正常退出。[宿主调试记录](evidence/manual-debug-20261206/terminal-c.txt)、[程序运行记录](evidence/manual-debug-20261206/terminal-a.txt)。

## 四、源码流程与 TCG

本次读到的 trans_ecall 和 trans_sret 是 QEMU 8.2.2 的指令翻译函数。以下源码说明将观察到的翻译和返回状态连接起来。

| 源码 | 作用 |
| --- | --- |
| `target/riscv/insn_trans/trans_privileged.c.inc`：trans_ecall | 生成用户环境调用异常处理操作 |
| `target/riscv/translate.c`：generate_exception | 保存客体 PC，生成异常 helper 调用，结束当前翻译路径 |
| `target/riscv/cpu_helper.c`：riscv_cpu_do_interrupt | 根据异常来源、特权级和委托状态交付异常，更新模拟 CSR 与入口 PC |
| `target/riscv/insn_trans/trans_privileged.c.inc`：trans_sret | 生成 sret helper 调用及翻译块退出操作 |
| `target/riscv/op_helper.c`：helper_sret | 检查权限，读取 sepc，更新 SIE、SPIE、SPP 和特权级，返回目标 PC |

TCG 解码客体指令，生成中间操作，再生成宿主机器码。trans 函数显示生成什么代码，helper 显示这些代码运行时改变什么状态。翻译块 TB 缓存生成代码，因此反复执行同一地址不必每次重新命中翻译函数。sret 改变执行环境，后续代码块按恢复后的状态选择。[QEMU Translator Internals](https://www.qemu.org/docs/master/devel/tcg.html)。

上一次地址翻译实验观察虚拟地址到物理地址的转换，涉及页表和 TLB；本次观察客体指令到宿主代码的转换，涉及 TCG 和 TB。两者在取指、访存时相遇，但缓存对象不同。[QEMU 8.2.2 异常交付源码](https://gitlab.com/qemu-project/qemu/-/blob/v8.2.2/target/riscv/cpu_helper.c#L1631)、[sret helper 源码](https://gitlab.com/qemu-project/qemu/-/blob/v8.2.2/target/riscv/op_helper.c#L264)。

## 五、实际问题与 AI 辅助分析

| 现象 | 定位和采用的处理 |
| --- | --- |
| thbreak 提示 No hardware breakpoint support in the target | 检查到 guest 没有有效远程连接，且 QEMU 被 host 暂停。先恢复 QEMU、重连 guest；最终顺序改为 guest 命中 ecall 后再附加 host |
| target remote 停在 Remote debugging using | TCP 连接建立后，QEMU 仍可能被 host 暂停，无法处理调试协议；由 host 继续执行后完成连接 |
| GDB 10.1 提示 Cannot access memory at address 0x800080 | 确认实际使用的是 SiFive GDB 10.1；默认自动选择压缩断点宽度会读取尚不可访问的用户地址。加入 `set riscv use-compressed-breakpoints off` 后重新设置断点 |
| 断点失败后继续运行，出现 No registers | 此时 hello 已执行完并退出，不是寄存器名称错误；重新开始一轮并先确认断点设置成功 |
| helper_sret 的 finish 停在 cpu_exec_setjmp | 以 finish 后 priv 为 0、guest PC 回到用户后继指令作为判断，不把动态代码返回停点本身视为失败 |
| 旧稿包含额外断点和重复输出 | 保留 ecall、sret、翻译函数、sret helper 和最终返回检查，删去额外异常入口断点及重复调用栈 |

压缩断点设置只作用于当前 GDB 会话，不关闭客体的压缩指令支持，也不修改内核。与断点选择有关的指令读取行为见 [GDB 开发者讨论](https://sourceware.org/pipermail/gdb/2022-June/050193.html)。实际交互按问题、背景和采用措施整理在[AI 辅助记录](evidence/manual-debug-20261206/ai-interaction.md)。

## 六、记录来源与历史材料

本次分析依据用户提供的 A、B、C 三终端交互文本，整理日期为 2026 年 12 月 6 日。保存时只去除聊天显示中的转义、HTML 空格及版式符号；各命令、指令地址和观察值保持不变。来源、摘录范围和结构化结果见[本次记录说明](evidence/manual-debug-20261206/README.md)与[observations.json](evidence/manual-debug-20261206/observations.json)。

前期自动调试观察保留在 [final-debug](evidence/final-debug/metadata.json)，对应另一构建的 ecall `0x800094`、用户返回 `0x800098` 和空闲页 31561。它们不替换本次手动交互中的 `0x800092`、`0x800096` 和 31553。前期记录还包含扩展的 CSR、异常交付和调用栈观察，工具为 [debug_lab5.py](../tools/debug_lab5.py)；独立 QEMU 的构建过程见[构建记录](evidence/debug-qemu-build.log)和[准备脚本](../tools/debug_lab5_prepare.sh)。本次复现以精简指南为入口，不需要重复这些准备步骤。
