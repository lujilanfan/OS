# Lab5：系统调用与异常返回的双重 GDB 调试

## 一、调试对象与方法

本实验以 `user/hello.c` 中的 `getpid()` 为观察对象，跟踪用户态发出系统调用、内核处理请求以及返回用户态的过程。`getpid` 能返回明确的 PID，适合同时检查异常控制流与系统调用结果。测试程序运行时的 PID 为 2。

调试使用 WSL2 Ubuntu 24.04、GDB 15.1 和 QEMU 8.2.2。系统 QEMU 用于常规实验，双重 GDB 使用由官方 8.2.2 源码构建的独立版本，构建选项启用调试信息并关闭优化，目标为 `riscv64-softmmu`。该版本保存在 `/home/lxj/.local/src/lab5-qemu-debug/build/qemu-system-riscv64`。构建过程见[调试版 QEMU 构建记录](evidence/debug-qemu-build.log)。

两个 GDB 的调试对象不同。客体 GDB 使用 `gdb-multiarch` 连接 QEMU 的 gdbstub，读取 RISC-V 寄存器并在 ucore 指令上设置断点；宿主 GDB 附加 Linux 中的 QEMU 进程，读取 QEMU 的 C 语言数据结构和调用栈。客体中的 `pc` 是被模拟处理器的指令地址，宿主调用栈中的地址属于 QEMU 进程，不能混用。

QEMU 以 `-kernel bin/ucore.img -S -gdb tcp:127.0.0.1:<port>` 启动。客体 GDB 先加载 `bin/kernel`，再通过 `add-symbol-file obj/__user_hello.out` 加载用户程序符号。本实验用户程序由 `tools/user.ld` 固定链接，`.text` 从 `0x800020` 开始，因此无需额外重定位用户符号。QEMU 的 `-S` 控制客体启动暂停，宿主 GDB 的暂停则控制 QEMU 进程本身，两种暂停分别由相应调试器解除。[QEMU GDB 文档](https://www.qemu.org/docs/master/system/gdb.html)说明了 gdbstub、启动暂停和 TCG 系统模拟中的硬件断点支持。

宿主系统的 `ptrace_scope` 为 1。启动 QEMU 的子进程通过 `PR_SET_PTRACER` 将附加权限授予本次宿主 GDB 的 PID。该设置只作用于调试进程；宿主 GDB 随后执行 `attach <qemu-pid>`，识别 QEMU 的主线程与 vCPU 线程。

## 二、从用户 ecall 进入内核的观察结果

编译优化将用户库中的内联系统调用封装展开到多个位置。调试脚本从用户 ELF 的反汇编中查找 `ecall`，并用 `a0 == 18` 筛选 `SYS_getpid`，因此断点针对运行时的请求类型，不依赖固定的 C 源码行号。

在选中的用户断点处，客体 GDB 输出为：

```text
=> 0x800094 <sys_getpid+12>: ecall
pc=0x800094 a0=18 a1=0
sstatus=0x8000000200046022 sscratch=0xffffffffc04b9000
```

`a0 = 18` 对应本实验的 `SYS_getpid`。`sscratch` 保存当前进程的内核栈顶，为用户陷入后切换到内核栈提供入口。该 ABI 使用 `a0` 传调用号，区别于某些其他系统的寄存器约定，调试条件应以当前用户库为准。

宿主 GDB 随后在 `trans_ecall` 停下，读取到 `ctx->base.pc_next = 0x800094`。调用栈经过 `decode_insn32`、`riscv_tr_translate_insn`、`translator_loop` 和 `gen_intermediate_code`。这里观察到的是 QEMU 为这条 RISC-V 指令生成执行代码的过程。

继续运行后，宿主在 `riscv_cpu_do_interrupt` 停下。进入该函数时，`exception_index = 8`，`env.priv = 0`，`env.pc = 0x800094`。函数返回后，状态变化为：

| 字段 | 观察值 | 含义 |
| --- | --- | --- |
| `env.priv` | 1 | 被模拟处理器进入 S 态 |
| `env.sepc` | `0x800094` | 保存触发异常的 ecall 地址 |
| `env.scause` | 8 | 用户态环境调用异常 |
| `env.pc` | `0xffffffffc0200d34` | 下一执行位置为 ucore 的 `__alltraps` |

此时客体 GDB 也在 `__alltraps` 的 `SAVE_ALL` 前停下，读取到相同的 `pc`、`sepc` 和 `scause`。宿主中的处理器状态与客体看到的 CSR 因而对应起来：前者显示模拟器如何修改处理器状态，后者显示这些修改如何成为操作系统的异常入口。

ucore 的 `SAVE_ALL` 利用 `sscratch` 切换内核栈并保存 Trap frame；`trap` 进入异常分发，`exception_handler` 将保存的 `epc` 增加 4，随后调用 `syscall`。`sys_getpid` 读取 `current->pid`，结果写回 Trap frame 的 `a0`。该阶段的用户请求号为 18，而返回值为 2，两者使用相同的参数/返回寄存器，但含义随调用阶段改变。

## 三、从 sret 返回用户态的观察结果

返回断点设置在 `__trapret` 中的 `sret`，并要求 `sepc` 等于选中 ecall 的下一条指令地址，同时要求 `SPP = 0`。该条件把观察对象限制为这次系统调用的用户返回路径。在执行 `sret` 前，客体输出为：

```text
=> 0xffffffffc0200dfe <__trapret+90>: sret
pc=0xffffffffc0200dfe a0=2 sepc=0x800098
sstatus=0x8000000200046020 sscratch=0xffffffffc04b9000
```

返回地址已经从 `0x800094` 变为 `0x800098`，避免再次执行同一条 `ecall`。返回现场的 `a0 = 2` 对应当前用户进程的 PID。`RESTORE_ALL` 在恢复通用寄存器前，根据 Trap frame 的特权级信息，把内核栈顶重新写入 `sscratch`；最后恢复的 `sp` 则是用户栈指针。

宿主 GDB 先命中 `trans_sret`，读取到待翻译指令地址 `0xffffffffc0200dfe`，随后命中 `helper_sret`。在 helper 入口，`env.priv = 1`、`env.sepc = 0x800098`、`env.gpr[10] = 2`。执行到源码的 `return retpc` 前，`env.priv` 已变为 0，`retpc = 0x800098`。此处调用栈的上一层为 `code_gen_buffer`，说明 helper 由动态生成的宿主代码调用。

继续执行后，客体硬件断点在用户地址 `0x800098` 命中：

```text
=> 0x800098 <sys_getpid+16>: sext.w a0,a0
   0x80009a <sys_getpid+18>: ret
pc=0x800098 a0=2
sstatus=0x8000000200046022 sscratch=0xffffffffc04b9000
```

宿主的 `env.priv = 0` 与客体返回用户指令位置的结果一致。解除调试后，用户程序继续输出 `I am process 2.` 和 `hello pass.`；init 回收用户进程后输出 `init check memory pass.`，空闲页数从 31561 恢复为 31561。该结果说明调试的返回位置之后，程序还能够继续完成用户执行及退出回收。

## 四、QEMU 对 ecall 和 sret 的处理

源码分析采用调试时构建的 QEMU 8.2.2，关键位置如下。

| 文件及位置 | 处理内容 |
| --- | --- |
| `target/riscv/insn_trans/trans_privileged.c.inc:21`，`trans_ecall` | 翻译 ecall，生成异常处理代码 |
| `target/riscv/translate.c:238`，`generate_exception` | 保存当前客体 PC，生成异常 helper 调用，终止当前翻译块的继续翻译 |
| `target/riscv/op_helper.c:29`，`riscv_raise_exception` | 设置异常号，并退出当前客体执行循环 |
| `target/riscv/cpu_helper.c:1631`，`riscv_cpu_do_interrupt` | 根据异常类型、当前特权级和委托设置，将异常交付至对应特权级 |
| `target/riscv/insn_trans/trans_privileged.c.inc:75`，`trans_sret` | 生成 sret helper 调用及翻译块退出操作 |
| `target/riscv/op_helper.c:264`，`helper_sret` | 检查执行权限、读取返回位置、更新状态位并恢复返回特权级 |

`trans_ecall` 统一生成用户环境调用异常号，`riscv_cpu_do_interrupt` 再按运行时的 `env.priv` 修正实际异常类型。本次请求来自 U 态，因此最终异常号仍为 8。异常已由固件委托给 S 态，QEMU 保存 `sepc`、`scause` 等状态，将 `pc` 设为 `stvec` 指定的入口，再把模拟特权级改为 S 态。相关实现见 [QEMU 8.2.2 异常交付源码](https://gitlab.com/qemu-project/qemu/-/blob/v8.2.2/target/riscv/cpu_helper.c#L1631)。

`helper_sret` 从 `sepc` 取得返回地址，根据 `SPP` 恢复特权级，将 `SPIE` 的值恢复到 `SIE`，再设置 `SPIE` 并清除 `SPP`。helper 返回 `retpc`，由翻译阶段生成的调用把该返回值写入模拟 CPU 的 PC。因而在 helper 内观察特权级变化与在用户入口观察最终 PC，分别对应同一条指令的两个执行阶段。该过程与 [RISC-V Supervisor ISA 对 SPP、SIE 和 SPIE 的规定](https://docs.riscv.org/reference/isa/priv/supervisor.html)一致；具体代码见 [QEMU 8.2.2 sret helper](https://gitlab.com/qemu-project/qemu/-/blob/v8.2.2/target/riscv/op_helper.c#L264)。

## 五、TCG 指令翻译与地址翻译的联系

本次在 `trans_ecall` 和 `trans_sret` 中观察到的是指令翻译：QEMU 解码客体 RISC-V 指令，生成 TCG 中间操作，再把这些操作生成为宿主机器码执行。`helper_sret` 调用栈中的 `code_gen_buffer` 是这一过程的运行时表现。翻译函数执行时并没有直接替 ucore 处理系统调用，实际异常交付发生在生成的代码运行并触发异常之后。

TCG 以翻译块 TB 组织代码，匹配执行地址及相关处理器状态后复用已生成的代码。因此，一个指令地址被反复执行时，翻译函数的断点未必每次都会命中；执行 helper 的断点与翻译函数的断点承担不同的观察任务。特权级改变会影响下一段指令的执行环境，`trans_sret` 生成的退出操作使执行流重新选择适合新状态的翻译块。[QEMU Translator Internals](https://www.qemu.org/docs/master/devel/tcg.html)对动态翻译、TB 状态及复用机制有进一步说明。

地址翻译调试研究的是客体虚拟地址如何经页表变为客体物理地址；TCG 指令翻译研究的是客体指令如何变成宿主可执行的指令。两种“翻译”的输入和输出不同。地址翻译仍会在 TCG 生成代码的取指、访存路径中发生，软件 TLB 缓存地址转换，TB 缓存已生成的执行代码。若在另一项双重 GDB 实验中于 QEMU 的页表遍历函数设置条件断点，观察到的主要是 MMU 处理；本次于 `trans_ecall`、`trans_sret` 设置断点，则直接进入指令翻译阶段。两者共用“客体停在目标操作前、宿主观察模拟实现”的调试方式。

## 六、调试问题与 AI 辅助分析

首轮调试在用户 `ecall` 前执行 `stepi`，返回提示符时 PC 已经是 `0x800098`，说明该次单步观察跨过了内核处理路径。随后只依据残留 `sepc` 设置返回条件，无法确保再次命中的 `sret` 就属于目标系统调用。另一方面，宿主在 `helper_sret` 中使用 `finish` 时，停在了 `cpu_exec_setjmp`，没有停在预期的 helper 调用返回边界；客体继续运行至退出后，再读取寄存器得到 `No registers.`。这组现象促使调试流程改用明确的控制流断点。

修订后的流程在 ecall 执行前就于 `__alltraps` 设置条件断点，要求 `scause = 8` 且 `sepc` 等于本次 ecall 地址；进入内核后再设置目标 `sret` 断点；离开 `sret` 前于用户返回地址设置硬件断点。宿主在 helper 内执行至 `return retpc` 所在源码行，读取变化后的状态，避免依赖动态代码调用栈的 `finish` 行为。修订后，客体和宿主均停在本次 `getpid` 的预定边界。

本次与 AI 的交互以实际输出作为下一步依据，过程如下。

| 实际情景 | 分析与执行 |
| --- | --- |
| 用户 ELF 中存在多条 ecall | 根据 `SYS_getpid = 18` 和实际反汇编设置条件断点，并加载用户符号，避免把同名的内核 `syscall` 当作用户封装 |
| 系统 QEMU 有函数符号，但缺少可直接使用的完整源码调试信息 | 构建独立的 QEMU 8.2.2 调试版本，使翻译函数、helper 参数和源码行均可读取 |
| 首轮出现 `No registers.` | 对照两个 GDB 的输出顺序，确认单步已跨过目标边界以及程序已退出；改为异常入口、返回指令、用户下一条指令三处显式断点 |
| helper 的上一层为动态代码 | 根据调用栈中的 `code_gen_buffer` 与 QEMU 源码区分翻译阶段和执行阶段，改用函数内源码位置观察返回状态 |

这些交互分别改变了断点选择、调试符号准备和宿主/客体协调方式。最后以客体 PC 回到 ecall 下一条指令且 `a0 = 2` 作为目标调用返回的检查条件。

## 七、复现与原始记录

在 Lab5 目录的 WSL 终端中，可用以下命令构建独立调试器并运行相同观察：

```sh
bash tools/debug_lab5_prepare.sh
make clean
make build-hello
python3 tools/debug_lab5.py
```

`debug_lab5.py` 使用两个 GDB 进程自动协调暂停、继续及断点，动态选择本地端口，并从当前 ELF 中重新提取指令地址。地址取决于构建产物，重新编译时不应把正文中的地址直接作为常量使用。

原始输出保存在以下文件中：

- [宿主 GDB 输出](evidence/final-debug/host-gdb.log)：QEMU 翻译函数、异常交付、helper 调用栈及处理器状态。
- [客体 GDB 输出](evidence/final-debug/guest-gdb.log)：用户调用号、异常入口、返回位置及返回寄存器。
- [客体串口输出](evidence/final-debug/serial.log)：`hello` 运行和用户进程退出回收结果。
- [调试阶段记录](evidence/final-debug/metadata.json)：使用的程序、镜像信息和各观察点的输出。
- [首轮调试输出](evidence/debug-attempt1/metadata.json)：单步与动态代码返回边界问题的原始记录。
- [自动协调脚本](../tools/debug_lab5.py)和[独立 QEMU 构建脚本](../tools/debug_lab5_prepare.sh)。
