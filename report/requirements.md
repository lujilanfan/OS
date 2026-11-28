# Lab5 要求与实现核对

本清单对应 `实验要求` 中的 12 个原始图像文件，用于定位实现、说明与运行记录。正式实验报告为 [report.md](report.md)，分模块规格与提示词为 [prompt.md](prompt.md)，COW 设计为 [cow-design.md](cow-design.md)，双重 GDB 分析为 [debug-gdb.md](debug-gdb.md)。

## 1. 原始材料逐页对应

| 原文件 | 要求或说明 | 实现与报告位置 | 核对依据 |
| --- | --- | --- | --- |
| `实验要求/1.png` | 了解首个用户进程创建、系统调用框架及 fork/exec/exit/wait | 主报告“整体逻辑”和四功能模块；`kern/process/proc.c`、`kern/syscall/syscall.c` | hello、exectest、exit、forktest 等用户程序日志 |
| `实验要求/2.png` | 从内核线程推进到实际 U 态程序，完成创建、复制、退出、让出和终止 | `proc.c`、`trap.c`、`trapentry.S`、`sched.c`；主报告四功能模块 | 用户程序汇总、正常关机与内存回收输出 |
| `实验要求/3(最重要).png` | 补齐 Lab2/3/4、四模块全部函数；双态 Trap 恢复；COW 代码/测试/状态设计与 Dirty COW；预加载思考 | 本清单第 2、3 节；主报告各模块和 Challenge；`cow-design.md` | 原评分日志、17 个用户程序、`tools/test_cow.c` 的临时注入输出 |
| `实验要求/4.png` | 目录结构及 mm/process/syscall/trap/schedule/user 的责任关系 | 主报告“整体逻辑”；各目录对应源码 | 静态实现与调用链；构建及运行记录 |
| `实验要求/实验报告要求.png` | Markdown；整体逻辑、核心函数、spec/prompt、AI 问题与解决、OS 原理对应和未覆盖知识；保留 lab5 标记、替换学号、Git 提交 | 本清单第 4 节；主报告、`prompt.md`、源码注释、根目录实验记录 | 文档核对、源码标记检查、最终 Git 提交回执 |
| `实验要求/实验讲解/1.png` | M/S/U 权限，受控系统调用，首个 U 态入口的启动问题 | 主报告“整体逻辑”“系统调用”“首次用户态进入”；`kernel_execve` 与 `__trapret` | U 态用户输出与双重 GDB 的特权转换观察 |
| `实验要求/实验讲解/2.png` | KERNEL_EXECVE 宏、init_main/user_main/kernel_execve 启动链；用户库经 sys_putc 输出 | `proc.c`、`user/libs/ulib.c`、`user/libs/stdio.c`；主报告首次用户进程模块 | `kernel_execve: pid = 2`、hello 用户输出及等待退出记录 |
| `实验要求/实验讲解/3.png` | a0/a1-a5 ABI、ecall、分发、返回；用户请求与内核语义分层 | `user/libs/syscall.c`、`kern/syscall/syscall.c`、`trap.c`；主报告系统调用模块 | 原评分系统调用断言与 exectest 的非法编号/返回值检查 |
| `实验要求/实验讲解/4.png` | 不能仅调用 do_execve；应构造内核栈顶 Trap frame 并走 __trapret/sret；正确入口、用户栈、特权位 | `kernel_execve`、`load_icode`、`forkrets`、`RESTORE_ALL` | hello、exectest 的有效 ELF 执行；双重 GDB 的 sret 观察 |
| `实验要求/实验讲解/5.png` | 通过 sscratch 切换用户/内核栈，保存完整现场并按 SPP 区分返回路径 | `kern/trap/trapentry.S` 的 SAVE_ALL/RESTORE_ALL，`trap.c` 的嵌套 tf 管理 | 连续系统调用、时钟抢占、嵌套 fork/COW 和双重 GDB 寄存器记录 |
| `实验要求/实验讲解/6.png` | exit/wait 分两阶段回收、僵尸、父进程唤醒、子进程过继与调度 | `do_exit`、`do_wait`、`do_kill`、`schedule`；主报告退出模块 | exit、spin、waitkill、forktree；init 进程数和内存恢复断言 |
| `实验要求/实验讲解/7.png` | guest 与 host 双重 GDB 跟踪 ecall/sret；加载用户符号；解释 QEMU 源码与 TCG；记录调试问题和模型交互 | `debug-gdb.md`、`tools/debug_lab5.py`、`tools/debug_lab5_prepare.sh`；本清单第 5 节 | `evidence/debug/` 中 metadata、两份 GDB 日志与串口日志 |

`3(最重要).png` 中个别函数签名尾部受横向滚动范围限制，一块接口参考文字被源图遮挡。对应函数名与职责可读，参数和返回类型以本次 `proc.h`、`pmm.h`、`vmm.h` 为准；其余功能和两个 Challenge 均已纳入上述映射。

## 2. 四功能模块及前置代码

| 范围 | 必需实现 | 关键检查 |
| --- | --- | --- |
| Lab2 前置 | `default_pmm.c` 的物理页管理；`pmm.c` 的初始化与启动映射 | 拆分、合并、空闲页计数；启动页表与 Sv39 格式一致 |
| Lab3 前置 | Trap 保存恢复、`trap` 与异常/中断分发 | 36 个机器字现场；U/S 双向返回；内核中 `sscratch=0`，用户运行时保存内核栈顶 |
| Lab4 前置 | `get_pte/page_insert/page_remove`、`proc_run/copy_thread`、`switch_to/schedule/cpu_idle` | 非叶权限、页 ref、TLB；context 字段与汇编槽位一致；只调度 RUNNABLE |
| 模块一 | `exception_handler`、`syscall`、`sys_exit/sys_fork/sys_wait/sys_exec/sys_yield/sys_kill/sys_getpid/sys_putc/sys_pgdir` | a0/a1-a5 ABI；ecall 后 epc+4；调用号边界与空槽；用户范围和权限检查；结果写回正确 tf |
| 模块二 | `init_main/alloc_proc/kernel_thread/do_wait/user_main/kernel_execve/do_execve/load_icode` | 启动链、完整 PCB 初值、ELF/BSS、用户栈与 SPP/SPIE、经 sret 进入 U 态；加载失败回收；等待与唤醒一致 |
| 模块三 | `do_fork/copy_mm/dup_mmap/copy_range` | 普通 fork 与 CLONE_VM 区分；父得 PID、子得 0；独立元数据/页表和 COW 数据隔离；失败逆序释放 |
| 模块四 | `do_exit/do_yield/do_kill` | idle/init 保护；先回收 mm 后僵尸；父进程唤醒、过继 init；PCB/栈由 wait 回收；kill 唤醒可中断等待者 |

上述运行行为使用 [GCC 13 汇总](evidence/final-check-gcc13-summary.json)和 [GCC 15 汇总](evidence/final-check-gcc15-summary.json)核对，两轮均包含 17 个用户程序，每项记录 `passed=true`、`exit_code=0`、`timeout=false`。原评分的独立结果分别见 [GCC 13](evidence/acceptance-grade-gcc13.log)和 [GCC 15](evidence/acceptance-grade-gcc15.log)，均为 `Total Score: 130/130`。两类记录分别检查课程评分匹配条件与追加行为断言，不能互相替代。

追加验证在临时 PCB 和 putc 处理中按 PID 汇集完整用户行，避免用户逐字符输出在抢占时交错造成误报；原始串口文本仍保留。31 个 `forktree` 分支、32 个 `forktest` 子编号和全部退出状态继续严格核对。相关验证器回归 12 项通过，见 [per-process-output-green.log](evidence/per-process-output-green.log)。镜像切换在产物时间戳领先 120 秒时仍正确运行目标程序，见 [resume-build-switch-metadata.json](evidence/resume-build-switch-metadata.json)。

## 3. 两个 Challenge

| 要求 | 对应实现/解释 | 证据 |
| --- | --- | --- |
| 实现 COW，普通 fork 语义保持 | `pmm.c:copy_range`、`vmm.c:dup_mmap/cow_resolve/do_pgfault` | `final-check-gcc13-cowtest.log`、`tools/test_cow.c` |
| 提供有限状态式说明 | `cow-design.md` 的私有可写、共享 COW、独占 COW、真正只读、未映射状态及转换 | 共享页 ref=2、写复制、ref=1 原地恢复和最终释放的断言 |
| 用户页写异常与内核 copyout 都正确 | VMA 可写检查、PTE_COW 标记、`copy_to_user` 逐页处理 | 嵌套 fork、wait 退出码写回、父子数据隔离和只读拒写 |
| 参考 Dirty COW，模拟错误并说明修复 | `cow-design.md` 的原始修复资料与模型边界；测试副本注入错误物理别名写入 | 输出 `vulnerable alias write changed parent readonly page: R -> X`；安全路径拒绝写入后父页仍为 R |
| COW 失败回收与资源恢复 | 分配失败不破坏旧映射；部分子映射撤销；退出后按 ref 释放 | 临时内核测试和 init 的空闲页/活动字节恢复断言 |
| 说明用户程序何时预加载 | 主报告 Challenge 2；Makefile 用户 ELF 链接、内核二进制嵌入、`KERNEL_EXECVE` 符号、`load_icode` | 当前 Makefile 和实际装载源码分析 |
| 比较常用 OS 的装载及原因 | 主报告 Challenge 2 | 区分内核镜像中的 ELF 数据与用户映射；说明本阶段未接入文件系统、文件映射和可执行程序检索机制 |

Dirty COW 的错误路径仅存在于临时注入测试。该模型检查内核绕过用户只读权限后对共享物理页的污染，不宣称完整重现 Linux 原漏洞中的并发取页与文件页缓存竞态。

## 4. 报告与提交要求

| 原要求 | 文档对应 |
| --- | --- |
| 1. Markdown 格式，以文字说明为主 | `report/report.md`，辅以调用链、表格和必要代码 |
| 2. 本章整体逻辑、实现顺序及功能关联 | 主报告整体逻辑；从前置内存、Trap 到启动、fork、exit/wait 的依赖关系 |
| 3. 每个功能的核心函数或模块理解 | 主报告四功能模块；`cow-design.md`、`debug-gdb.md` 的扩展说明 |
| 4. 每个练习的 spec 与 prompt 写法 | 主报告相应模块；`prompt.md` 按输入输出、正常行为、边界、资源和验证组织 |
| 5. AI 生成代码中的 bug 与解决过程 | 主报告问题分析；原始失败和修复后验证日志；`prompt.md` 的真实任务内容归并 |
| 6. 实验知识与 OS 原理对应、含义、关系和差异 | 主报告知识点对应：特权隔离、系统调用、进程地址空间、COW、调度与生命周期 |
| 7. 原理中重要但实验未覆盖的知识 | 主报告对多核同步/TLB shootdown、完整文件系统、信号/权限模型、生产级调度和虚拟内存机制的讨论 |
| 报告置于 Lab5 目录 | `report/report.md` 位于当前 Lab5 根目录下的 report 子目录，根目录实验记录给出入口 |
| 保留 lab5 注释并将 YOUR CODE 改为学号 | 当前代码中保留模块标记及学号；最终源码检查不应遗留占位标记 |
| 上传小组 GitHub/Gitee 仓库 | 代码、报告和验证记录已推送同源 lab5 分支，提交 `0d2db149`；根目录实验记录及交付说明提供回执 |

## 5. 双重 GDB 分支任务的证据检查

完整调试的目标观察是同一个用户系统调用的 U→S→U 过程。需要同时保留以下记录：

1. guest GDB 加载内核与所选用户 ELF 的符号，暂停在用户 `ecall` 前，记录调用号、参数、PC、栈和特权状态。
2. host GDB 附加 QEMU，确认异常来源是所选用户调用，跟踪 QEMU 异常处理而非其他 SBI 调用。
3. 系统调用结束后，guest 暂停在返回 U 态的 `sret` 前；host 观察 `helper_sret` 对 PC、特权与状态位的处理，guest 确认回到原用户调用后继指令。
4. 源码分析区分 `trans_ecall/trans_sret` 的 TCG 翻译与运行时 helper，联系此前地址翻译实验的 TLB 快路径、慢路径及页表遍历。
5. 记录实际发生的符号加载、重名函数定位、断点筛选、host/guest 暂停协调等问题，说明模型辅助时给出的情境、分析和采用的修改。

本轮重新构建后，`evidence/final-debug/metadata.json` 已记录 `PASS: ecall U->S and sret S->U observed by both GDBs`。同目录 `host-gdb.log`、`guest-gdb.log` 和 `serial.log` 分别保留宿主、客体与用户运行输出；客体在 `getpid` 的 ecall 后继指令返回，`a0=2`，串口输出 `hello pass.` 与 `init check memory pass.`。此前 `evidence/debug/` 中的调试记录一并保留，工具入口为 `tools/debug_lab5.py`。

补充核对：`exit` 后没有执行用户库的 `BUG: exit failed.`；双 GDB 以目标 ecall 地址、调用号和返回位置关联同一次请求。`softint.c` 中的旧 x86 指令已注释，该程序仅覆盖正常退出；`divzero.c` 验证 RISC-V DIVW 除零结果为 -1，不计作除零异常测试。
