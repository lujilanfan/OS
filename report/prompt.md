# Lab5 实现规格与提示词

本文件按模块整理本次实施中使用的任务指令、接口约定和检查条件。各节代码块由本次分工指令归并，不按用户与 AI 的对话轮次编号，也不作为逐字会话导出。用户最初提出的任务是：

> 在lab5实验目录下，完成本次lab5实验。实验要求见目录中截图，请你认真阅读实验要求后，完成本次实验，并撰写实验报告。除本目录下所有实验要求外，也可以借鉴lab4实验的提示词与改进模式等经验教训，尽量一次就能达到最好效果。注意，本次实验已经完成了一部分，请你继续完成，直到彻底实现实验要求。

规格以本次目录中的源码和要求为准。沿用 Lab4 的方法是先确定接口、正常行为、边界和资源责任，再要求 AI 在指定文件内实现并保留验证依据。Lab4 的内核线程退出实现不能直接作为 Lab5 的退出实现；本次增加了用户地址空间、等待回收和孤儿进程处理。

## 1. 前置实现与集成边界

### Spec

输入是 Lab5 骨架和 Lab2、Lab3、Lab4 已有机制。输出应是可编译、可启动的同一套内核：物理页分配、Sv39 页表、Trap 保存恢复、进程上下文与调度必须使用一致的数据结构。

正常路径从启动映射进入 `kern_init`，完成内存自检、进程初始化、时钟初始化后进入调度。物理页拆分与归还维护空闲块顺序；页表非叶项只设置有效位，叶项保存 R/W/X/U 等权限；修改映射后刷新 TLB。

边界包括分配失败、同一物理页覆盖原映射、重复删除映射、缺失的页表层，以及 S 态内部异常嵌套。资源检查同时使用空闲物理页数和内核活动分配字节数，避免只检查一个恒定返回值。正式内核不保留评分测试调用；评分注入和额外测试均在临时副本中执行。

### Prompt

```text
先读取目录中的要求图、tools/test_lab5.c 和全部 user/*.c。
记录原始 make grade 的失败输出，再补齐所有 lab2/lab3/lab4 标记。
保留当前实验框架，按物理内存、页表、Trap、进程、系统调用的依赖实现。
Sv39 非叶 PTE 不能设置 R/W/X/U，映射变更要维护引用计数与 TLB。
不要放宽评分断言，也不要把评分 hook 写入正式源码。
构建、评分、正常 QEMU 运行与退出回收分别验证，结果保留原始日志。
```

原始骨架在测试注入阶段找不到 `proc_init`，因此先建立进程函数及其前置依赖，再开展运行验证。后续还检查了大块分配取整、小对象空页归还和活动字节统计，使 init 的回收断言具有实际意义。

## 2. 功能模块一：用户态系统调用

### Spec

| 项目 | 约定 |
| --- | --- |
| 输入 | 用户 Trap frame；`a0` 为调用号，`a1`—`a5` 为五个机器字参数 |
| 输出 | 正常返回结果写回该 Trap frame 的 `a0`；`exit` 成功时不返回 |
| 异常入口 | `CAUSE_USER_ECALL` 的返回地址前移 4 字节，再调用分发器 |
| 分发范围 | 实现 exit、fork、wait、exec、yield、kill、getpid、putc、pgdir；越界编号和空槽返回 `-E_INVAL` |
| 指针参数 | 按当前 `mm` 验证范围、溢出与读写权限，不能信任用户给出的内核地址 |
| 上下文 | 嵌套 Trap 保存原 `current->tf`；用户返回边界处理退出标志与调度请求 |

用户封装使用固定寄存器约束传入五个参数并取得机器字返回值，再转换成接口声明的 `int`。这避免了从不存在的可变参数读取数据，也避免使用 `sd` 向四字节 `int` 写八字节。

### Prompt

```text
实现 kern/trap/trap.c 与 kern/syscall/syscall.c 的用户系统调用链。
与 user/libs/syscall.c 保持 a0=调用号、a1-a5=参数的 ABI 一致。
ecall 固定为4字节，先增加 epc 再分发；判界时同时检查编号与空槽。
sys_* 转交对应 do_*，用户指针按当前地址空间验证。
修复用户封装的固定字宽和寄存器输出约束，完整保留返回值符号。
RESTORE_ALL 区分返回 S/U 态，用户态返回前保存内核栈顶到 sscratch。
用评分 Trap-frame 测试、真实用户程序和非法编号回归验证，不能仅检查打印。
```

测试对应 `tools/test_lab5.c` 的系统调用断言和 `user/exectest.c`。后者直接检查完整 RV64 错误返回字，覆盖调用号 0、空槽 5、越界 32、`0xffffffff` 和全 1 的 64 位编号。

## 3. 功能模块二：创建并装载第一个用户进程

### Spec

输入为程序名及其长度、内存中的 ELF 镜像及其大小。`alloc_proc` 初始化全部 PCB 字段；`proc_init` 建立 PID 0 的 idle 与 PID 1 的 init。init 创建 `user_main`，后者通过二进制符号选择目标程序。

`load_icode` 检查 ELF 头、程序头范围、段偏移和大小、用户地址范围及可执行入口，建立独立页表和 VMA，按段权限分配页面。每页先清零再复制文件内容，覆盖 BSS 和段边界空隙。用户栈登记为可读写栈区域，顶部四页预先分配。

装载成功后，Trap frame 的 `epc` 指向用户入口，用户 `sp` 为 `USTACKTOP`，`SPP=0`、`SPIE=1`，恢复期间 `SIE=0`。内核启动路径必须主动进入统一 Trap 返回汇编，最终执行 `sret`。装载失败返回负错误码，已分配的新页面、页表、VMA 和临时镜像均被释放，旧地址空间仍可继续运行。

`do_wait` 的返回值为 0 或负错误码，退出码通过合法的 `int *` 写回。它只等待调用者自己的子进程；指定 PID 不存在或没有可等待子进程时返回 `-E_BAD_PROC`。检查子进程与进入睡眠必须位于同一临界区。

### Prompt

```text
实现 alloc_proc、kernel_thread、load_icode、do_execve、kernel_execve、
user_main、init_main、proc_init 和 do_wait。
保证 ELF 边界与权限、SPP/SPIE、用户栈四页预映射、整页清零和 BSS 正确。
exec 用户输入先保存到内核，新 mm 构造成功后再提交并回收旧 mm；失败保留旧镜像。
kernel_execve 在当前内核栈顶构造 Trap frame，再调用 forkrets，
由 __trapret/sret 首次进入 U 态，不能只调用 do_execve 后返回原内核 C 栈。
wait 使用 copy_to_user 写退出码，复制成功后再回收 PCB 与内核栈。
init 等全部用户后代退出，断言进程表、活动分配和空闲物理页恢复后正常关机。
```

对应的追加测试任务是：

```text
在 user/exectest.c 的用户数组中构造有效的最小 ELF。
机器码执行 li a0=1、li a1=42、ecall；独立用户入口，PT_LOAD 为 RX。
父进程 fork，子进程用原始 SYS_exec 执行该 ELF，父进程 wait 必须得到42。
再测试坏 ELF、越界 offset/memsz、无执行入口和无效指针，
每次错误返回后检查原全局标记和原程序仍可继续执行。
补充 ABI 非法调用号与返回值邻接 canary 检查。
不要在并行实现时争用同一构建目录，由主任务统一运行。
```

## 4. 功能模块三：复制用户进程

### Spec

输入为 `clone_flags`、子进程栈指针和父 Trap frame。成功时父进程取得子 PID，子进程从同一返回位置取得 0；子进程具有独立 PCB、内核栈、Trap frame 与首次调度上下文。

普通 `fork` 保持私有地址空间语义。父子拥有独立的 VMA 元数据与用户页表，初始物理页内容一致，此后的私有写入互不影响。COW 仅推迟实际页复制，不改变这一语义。`CLONE_VM` 则直接共享同一 `mm` 并增加其引用计数。

创建失败时按已获得资源的逆序回收。PID、哈希表、进程链表和父子链全部准备好后才唤醒新进程。部分 COW 复制失败后，父进程可以保留独占 COW 映射，下一次写入按引用数恢复权限，不能简单把所有父页恢复成可写。

### Prompt

```text
实现 do_fork、copy_mm、copy_thread、dup_mmap 和 copy_range。
普通 fork 与 CLONE_VM 分开，前者建立独立 mm/VMA/页表，后者仅共享 mm。
copy_range(..., share=false) 使用 COW，子 Trap frame 的 a0 为0，父返回子PID。
可写共享物理页必须同时撤销父子 PTE_W，标记 COW 并维护 ref、TLB。
正确建立 PID、哈希、父子兄弟链及 context.ra/context.sp，完成后再置为可运行。
失败时回收目标映射、中间页表、根表、VMA、内核栈和 PCB。
用 forktest、forktree、cowtest 检查多次复制、继承关系、隔离和最终回收。
```

## 5. 功能模块四：退出、让出与终止

### Spec

`do_exit(code)` 禁止结束 idle 和 init。普通进程先切回内核启动页表，减少地址空间使用者计数；最后一个使用者释放用户映射和页表。随后保存退出码、进入 `PROC_ZOMBIE`、唤醒等待父进程并将子进程过继给 init，最后调度离开。当前内核栈和 PCB 由之后的 `wait` 释放。

`do_yield()` 设置重新调度标志并返回 0，由返回边界执行调度。`do_kill(pid)` 检查进程存在且允许终止，设置 `PF_EXITING`，唤醒可中断等待者；目标在合适的内核边界执行退出。非法 PID、僵尸和已处于退出过程的目标返回错误。

### Prompt

```text
实现 do_exit、do_yield、do_kill，并与 do_wait 和 trap 返回边界一起核对。
exit 先回收用户 mm，保留当前 PCB/kstack，置僵尸后通知父进程并调度离开。
退出父进程的子女要重新接到 init，双向兄弟指针同时维护。
wait 的睡眠和 exit 的唤醒不能丢失；kill 需唤醒 WT_INTERRUPTED 等待者。
用 exit、spin、waitkill 和 forktree 检查退出码、忙循环终止、等待者被kill、孤儿回收。
正常 make qemu 必须打印全部用户结束和内存恢复，再由 SBI 正常关机。
```

## 6. Challenge：COW、错误写入模型与预加载

### Spec

COW 的输入为带 VMA 权限的用户映射。状态至少区分私有可写、共享 COW、独占 COW、真正只读和未映射。写入共享 COW 页时复制整页；独占时原地恢复权限；真正只读页不得因写异常获得写权限。内核 `copy_to_user` 也必须检查当前权限并解除 COW，不能借助物理页别名绕过保护。

Dirty COW 部分以公开漏洞资料和 Linux 修复为参考，构造确定性的错误写入模型与安全路径对照。ucore 缺少原漏洞涉及的文件页缓存、`madvise`、`/proc/self/mem` 和取页重试机制，模型结论限定为共享物理页的权限绕过与隔离修复。

预加载问题根据当前 Makefile 和链接符号解释三个时刻：宿主机编译用户 ELF、内核链接时把 ELF 嵌入内核镜像、运行时 `load_icode` 解析 ELF 并建立用户映射。再比较常用系统通过文件系统查找程序、建立文件映射和按需装页的机制。

### Prompt

```text
实现 COW，并写出按单页状态划分的状态转移和引用数变化。
写异常必须同时检查 VM_WRITE 与 PTE_COW，不能将一般只读页变成可写。
补充 ref>1 复制、ref=1 原地恢复、嵌套 fork、内核 copyout、拒写和回收测试。
阅读 dirtycow.ninja 及其链接的原始修复，
在临时测试副本中模拟错误内核别名写入，再对照 copy_to_user 的拒绝与解共享行为。
解释模型与 Linux 原竞态的差别，不把简化模型写成原漏洞的完整复现。
依据 Makefile、_binary_obj___user_* 符号和 load_icode 回答程序何时已在内存，
区分镜像嵌入和用户地址空间装载，并说明本阶段没有文件系统支持的影响。
```

## 7. 验证与双重 GDB 调试

### Spec

验证覆盖原评分与独立行为测试。用户程序运行检查目标输出、预期异常、进程全部结束、内存恢复和 QEMU 正常退出，不能仅以终端出现某个 `pass` 字样判定。坏 ELF 回归还需检查失败后原进程仍运行。

双重 GDB 使用两个调试层：guest GDB 加载内核与所选用户 ELF 的符号，在用户 `ecall` 前和返回用户态的 `sret` 前暂停；host GDB 附加到 QEMU，观察相应异常与特权返回实现。主机断点按 guest PC 和异常来源筛选，避免把控制台 SBI 调用当作用户系统调用。

### Prompt

```text
按 tools/grade.sh 运行原评分，再运行全部 user/*.c 和临时注入的 COW/SLOB 测试。
保留命令、版本、输出、超时和退出状态，检查最后的物理页与内核活动分配恢复。
单独构建带调试符号的 QEMU，调试副本不改变正式内核行为。
guest GDB 加载 bin/kernel 后，再 add-symbol-file obj/__user_hello.out；
从当前反汇编定位 ecall 与 sret，不复制讲义中随版本变化的固定地址。
host GDB 跟踪 QEMU 处理用户 ecall 和 sret 的路径，核对 guest 的 PC、
priv、sepc、scause、sstatus、sp 和 sscratch 变化。
阅读 trans_ecall、generate_exception、riscv_cpu_do_interrupt、trans_sret、helper_sret，
区分 TCG 翻译时生成代码和运行时执行 helper，并联系地址翻译实验。
记录确实发生的符号加载、断点协调等问题和处理依据，不把文档示例写成运行结果。
```

原评分结果保存在 `evidence/acceptance-grade-gcc13.log` 和 `evidence/acceptance-grade-gcc15.log`。两版本用户程序与额外内核测试汇总为 `evidence/final-check-gcc13-summary.json` 和 `evidence/final-check-gcc15-summary.json`。双重 GDB 的命令和观察按 [调试记录](debug-gdb.md) 与其原始日志核对。


### 本次手动演示的约束与反馈

前述规格保留了早期自动观察的扩展字段。本次用户要求参考教师视频、明确每个命令所属终端，只修改命令和文档，不修改代码与配置；在程序能够跑通后继续删除不必要的命令和多余展示，另存精简 TXT。

根据实际报错，先区分 host 暂停和 guest 未连接，再核实 make gdb 在用户终端选中的 SiFive GDB 10.1；加入当前会话的压缩断点设置后复现原断点及返回过程。最终以调用号 18、返回 PID 2、PC 加 4 和 priv 从 1 到 0 作为必要观察。用户提供的成功交互采用 `0x800092 → 0x800096`，报告和指南随之更新。

实际问题与采用措施见[AI 交互整理](evidence/manual-debug-20261206/ai-interaction.md)。该文件区分原问题、分析修正和实施结果，不将过程摘要写成完整逐字对话。

## 8. 最终复核中的追加任务

### ELF 空段组合输入

Spec 为：每个 `PT_LOAD` 都满足 `filesz <= memsz`，即使 `memsz=0` 也先检查文件范围；真正的零文件、零内存段可以忽略。失败不得替换当前进程映像。

本轮审查发现装载器提前跳过空内存段。随后增加包含正常 RX 段与 `filesz=4,memsz=0` 段的组合输入，用子进程执行它，父进程检查拒绝后退出码为 0。修复前该子进程反而执行到有效代码并以 42 退出，父断言失败；修复后拒绝该 ELF，并保留合法空段仍能执行的回归。

### 分配失败与验证器

Spec 为：页表和 COW 分配失败保持既有映射与内容，部分复制失败能够回收新地址空间。验证器不能仅因内核正常关机就认定用户用例执行到成功位置。

以下内容按实际分工指令归纳：

```text
只在 tools/test_cow.c 的临时内核副本包装 PMM 分配回调，以预算制造失败。
检查 get_pte、pgdir_alloc_page、COW 新页分配及部分 dup_mmap 的失败与回收。
每次恢复真实分配器后，核对 PTE、ref、整页内容、空闲页与活动分配。
增强 verify_lab5.py，逐程序读取源码和输出，检查成功标记、预期 cause/地址、
主进程和全部子进程退出状态，并记录工具版本与源码/镜像关联信息。
退出码观察只插入临时副本；不修改正式内核，不放宽原评分断言。
```

相关记录为 [ELF 修复前](evidence/red-empty-segment.log)、[修复后](evidence/green-empty-segment.log)、[分配失败](evidence/fault-paths-hello.log)、[验证器修订前](evidence/verifier-regression-red.log)与[修订后](evidence/verifier-regression-green.log)。

### 程序切换与并发输出复核

程序切换的 Spec 为：已有镜像即使时间戳领先当前时间，`build-forktest` 也必须实际选择 `forktest`；不能仅观察 make 是否返回 0。测试先构建 hello，再将最终镜像和内核 ELF 的时间戳推进 120 秒，切换后核对实际程序名、结果及资源恢复。对应 [修复前](evidence/red-build-switch-metadata.json)和[修复后](evidence/resume-build-switch-metadata.json)。

并发验证的 Spec 为：系统调用逐字符输出允许交错，验证器仍需精确核对程序结果、退出码和分支覆盖。临时副本按 PID 缓冲完整用户行并记录退出状态，正式内核与原评分断言保持现有语义；漏掉任何必需分支仍应失败。

```text
阅读 exit 与 forktree 的实际串口输出，区分进程行为失败与逐字符输出交错。
先为已有误报建立回归，再让临时测试副本按进程观察完整输出行。
保留原始串口文字；记录每个进程的退出状态；核对 forktree 的全部 31 个分支。
缺少分支、错误退出码、预期故障缺失或实际 panic 都应失败。
最终用 GCC 13 和 GCC 15 运行全部用户程序；正式镜像另做正常运行和双重 GDB。
```

本轮新增回归共覆盖并发提示行、退出观察出现在行中、完整分支提取及缺失分支拒绝；与此前用例合计 12 项通过，见[验证器回归结果](evidence/per-process-output-green.log)。
