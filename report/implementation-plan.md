# Lab6 调度器实现与验证计划

> **For agentic workers:** 在当前会话按本计划逐项实现和审核；用户已要求完成全部实验，直接执行到验收和报告定稿。

**Goal:** 完成 2026 版 Lab6 的前置迁移、调度框架、RR、Stride、两个 Challenge、定量比较及 Markdown 报告，并按课程目录和分支要求交付。

**Architecture:** 以课程 `lab2026/lab6.zip` 为骨架，迁入已完成的 Lab5 内存、进程、Trap 与用户调用实现。所有策略共用 `sched_class` 和一套队列不变量；以宿主机直接执行同一份 C 策略代码验证确定性行为，再在 RISC-V QEMU 中验证用户程序、时钟抢占、公平性和资源回收。正式内核与测试注入保持分离。

**Tech Stack:** C、RISC-V RV64/Sv39、GNU Make、GCC 13/15、WSL2 Ubuntu 24.04、QEMU 8.2.2、Python 3、Markdown。

---

## 文件职责

- `code/kern/process/proc.[ch]`：保留前置进程语义，初始化队列节点、时间片、Stride 和扩展策略状态。
- `code/kern/trap/trap.c`、`code/kern/driver/clock.[ch]`：连续时钟事件、统一 tick、实际运行时间读取。
- `code/kern/schedule/sched.[ch]`：调度类、关中断临界区、入出队、运行时间记账和编译时策略选择。
- `code/kern/schedule/default_sched.c`：RR 五个接口。
- `code/kern/schedule/default_sched_stride.c`：斜堆、回绕比较和正步长。
- `code/kern/schedule/sched_basic.c`：FIFO、SJF、SRTF、静态优先级和 MLFQ。
- `code/libs/rbtree.[ch]`、`code/kern/schedule/sched_cfs.c`：红黑树及经典 CFS 的 vruntime、权重、粒度和唤醒处理。
- `code/kern/syscall/syscall.c`、`code/user/libs/*`：课程 gettime/setpriority；实验扩展 CPU 时间和 burst hint。
- `code/tools/test_rr_stride.c`、`code/tools/test_basic.c`、`code/tools/test_rbtree.c`：直接链接正式 C 代码的行为测试。
- `code/tools/verify_lab6.py`、`code/user/schedbench.c`：QEMU 全程序与策略矩阵、原始输出和结构化结果。
- `report/report.md`、`report/prompt.md`、`report/requirements.md`、`report/交付核对说明.md`：正式报告、完整任务指令、要求对应和独立交付说明。
- `report/evidence/`、`report/images/`：原始源码包、命令输出、测试数据及真实运行界面图像。

## 任务 1：骨架与前置实现

- [x] 保存课程下载地址、原包 SHA-256、目录原始要求和来源记录。
- [x] 未修改骨架执行 `make grade`，保存失败输出，检查失败来自未完成代码。
- [x] 逐文件迁入 Lab5 已完成的物理内存、页表、COW、Trap、ELF、进程及 ABI；保留课程本次新增的调度头文件、测试和 priority/matrix 程序。
- [x] 按当前实验保留 `lab2/3/4/5/6` 注释与学号；不得保留空实现。

运行：`make -C code grade`。初始预期：构建因未完成进程/调度接口失败；后续应正常启动。

## 任务 2：框架与 RR

- [x] 先建立 RR 测试：空队列返回 NULL、FIFO 选择、任意节点出队、队列计数/归属、有效片保留、无效片重置、耗尽后设置 need_resched。
- [x] 在仅有空模块时编译/执行测试，保存未满足接口的失败证据。
- [x] 完成 PCB 初始化，`rq=NULL`、`list_init(run_link)`、`skew_heap_init(lab6_run_pool)`、`time_slice=0`、`stride=0`、`priority=1`。
- [x] `schedule` 在关中断下清标志、将非 idle 的当前可运行进程入队、选取并移除下一进程、空队列回 idle、增加 runs 后切换。
- [x] RR 用 `list_add_before` 入尾、`list_del_init` 出队；同时维护 `rq` 与 `proc_num`。时钟只调用 `sched_class_proc_tick(current)`。
- [x] 执行 RR 原评分、用户程序及边界测试，记录实际输出。

关键状态转移：

```c
if (proc->time_slice > 0) proc->time_slice--;
if (proc->time_slice <= 0) proc->need_resched = 1;
```

## 任务 3：Stride

- [x] 先加入多进程选择、非根删除、连续公平分配、32 位回绕、优先级 0 和超大值的测试，运行并记录失败。
- [x] 用 `BIG_STRIDE=0x7fffffffU`，比较无符号差值并按半范围解释顺序；相同 stride 按 PID 打破平局。
- [x] 先从斜堆取出被选节点，再增加 `max(1, BIG_STRIDE/effective_priority)`，再插回堆，以保证 pick 后堆仍有效；框架随后统一 dequeue。
- [x] 增加共同虚拟进度，长期睡眠或新建进程在入队时与当前基线对齐，保持回绕比较的半范围前提。
- [x] 默认选择 Stride；运行 `priority` 并记录各权重实际迭代量，不能只依赖其四舍五入输出。

分配关系：`n_i * floor(BIG_STRIDE / weight_i)` 的差被最大一步约束；静态持续运行且等时间片时，调度次数近似与权重成比例。

## 任务 4：Challenge 1 基本策略与负载

- [x] 为 FIFO、SJF、SRTF、静态优先级和 MLFQ 分别写行为测试，验证其预期选择和抢占规则。
- [x] FIFO/SJF 的 tick 不发时间片抢占请求；SJF 按明确声明的 CPU burst 选择，说明预测输入的来源。
- [x] SRTF 按剩余声明时间选择并在更短任务就绪时请求调度；静态优先级选择较大权重，同权重轮转。
- [x] MLFQ 使用 3 层和 1/2/4 tick 配额，耗尽降级，定期整体提升；不能靠主动 yield 重置已消耗配额。
- [x] `schedbench` 使用同一组 CPU 服务需求，统一起点，父进程汇集响应/周转/CPU 服务数据；声明的 burst 与实际测量分开记录。
- [x] 宿主机负载覆盖同时到达、分批到达、长短混合、持续竞争和主动让出；计算等待、响应、周转、公平度及切换次数。

## 任务 5：Challenge 2 经典 CFS

- [x] 先写红黑树插入/删除/空树/随机序列测试，递归检查排序、父指针、根黑、红子约束和各路径黑高。
- [x] 实现独立红黑树，只存 PCB 内嵌节点，不动态分配。
- [x] 先写 CFS 等权、不同权重、短时主动让出仍记账、唤醒定位及最小虚拟时间单调测试。
- [x] 框架在 tick、schedule 和 CPU 时间查询前按 `rdtime` 记账；CFS 增量为 `delta_exec * 1024 / weight`，保留余数避免短段取整丢失。
- [x] CFS 以 `(vruntime,pid)` 排树、维护单调 min_vruntime，新建/唤醒按基线定位；按目标延迟、总权重和最小粒度计算本次运行预算。
- [x] 参考 Linux 6.5 经典 CFS 文档与实现，明确本实验单 hart、精简权重接口和生产 Linux 的差异。

## 任务 6：构建与真实运行验证

- [x] GCC 13 和 GCC 15 各运行原 `make grade`，不放宽原断言。
- [x] 宿主 C 行为测试和红黑树随机测试通过。
- [x] 两编译器分别运行全部用户程序；各策略至少运行 hello、调度混合负载和进程回收，RR/Stride/CFS 追加公平竞争。
- [x] 检查预期非法访存、退出状态、用户完成位置、进程全部退出、空闲物理页和内核活动分配恢复、QEMU 正常结束。
- [x] 验证程序切换、策略切换、提前退出和缺少输出不能被误判通过；保留 manifest 的源码、工具版本与镜像关联。
- [x] 将正式默认镜像恢复为 Stride/priority，并执行根目录 `make qemu`。

## 任务 7：报告与定稿

- [x] 覆盖所有 12 张要求和讲解图中的问题，建立逐项对应表。
- [x] 报告写整体逻辑、五个接口、Lab5/6 差异、启动/调度流程图、RR 片长影响、优先级与多核 Prompt 扩展、Stride 比例与回绕证明。
- [x] 两个 Challenge 给出实现、测量输入、指标定义、实际结果、适用范围和实验条件。
- [x] `prompt.md` 保存完整模块指令、接口、边界和验收标准；明确本次实际修改和发现的问题，不虚构对话轮次。
- [x] 原始测试图像使用系统/应用工具捕获，禁止把文字日志绘制为假终端；静态数据图可另行绘制并明确为图表。
- [x] 应用 `lab-report-final-edit`，检查报告和日志的一致性；缺项与交付状态写独立说明。

## 任务 8：课程提交结构

- [x] 使用 lab6 独立 Git 分支，沿用小组仓库，保留 lab5 工作区。
- [x] 仓库包含 `code/`、`report/report.md`、`report/prompt.md` 和 `report/images/`；根 Makefile 转交 code。
- [ ] 检查所有本地 Markdown 链接、图像、占位、Git diff 和干净构建，记录提交与远端回执。

## 验收边界

原评分只覆盖其列出的项目，额外测试另行列出。性能结果只用于相同虚拟机和既定负载下的比较，不外推真实多核平台。CFS 为经典 vruntime 思路的 ucore 实现，不称为对当前 Linux 调度器的完整移植。小组信息沿用 Lab5，代码责任按本次模块列示，保留可核查的事实。
