# Lab6 实现规格与完整提示词

本文件记录本次实施使用的任务约束、接口规格和执行指令，按模块汇总，不将整理后的指令冒充逐字会话导出，也不虚构人工对话轮次。最初任务为：

> 在lab6实验目录下，完成本次lab6实验。实验要求见目录中截图，请你认真阅读实验要求后，完成本次实验，并撰写实验报告。除本目录下所有实验要求（包括challenge）外，也可以借鉴lab5实验的提示词与改进模式等经验教训，尽量一次就能达到最好效果。

本次以目录中的 12 张图像与课程 2026 版 `lab6.zip` 为规格来源，沿用 Lab5 的接口核对、临时测试副本、完整用户行为检查及编译器交叉验证方式。

## 1. 前置迁移与整合

### Spec

输入为课程 Lab6 骨架及已完成的 Lab5 代码。物理页、Sv39 页表、COW、ELF 装载、U/S Trap 返回、进程创建/退出/等待和系统调用 ABI 继续使用同一套实现。保留 Lab6 的 PCB 扩展、调度接口、斜堆、`priority`、`matrix` 和原评分断言。

创建、就绪、睡眠、退出与回收必须和运行队列一致。PCB 与内核栈由父进程等待后回收；当前运行进程和 idle 不得出现在普通运行队列中。所有原始来源、失败输出和最终输出分别留存。

### Prompt

```text
完整阅读 lab6 实验要求目录中的 1—5.png 和 实验讲解/1—7.png。
从课程 lab2026/lab6.zip 获取与 function1-1/1-2/2/3 标记一致的骨架，保存原包和下载校验记录。
先执行原骨架 make grade，保存未完成状态的输出，再迁入 Lab5 已完成的前置机制。
保留 Lab6 的调度结构与原测试，不复制 Lab5 的旧 schedule 作为本次最终实现。
核对 Sv39 非叶项、COW 权限与引用计数、ELF 失败回滚、用户 ABI 和双态 Trap 返回。
源码保留各 lab 标记及学号；不遗留 YOUR CODE 或空函数。
正式源码放 code/，报告、prompt、图像和证据放 report/。
编译、原评分、正常 QEMU、用户程序行为与退出回收分别验证。
```

## 2. 功能模块一：PCB、时钟与调度框架

### Spec

`alloc_proc` 先保留前序字段初始化，再设置 `rq=NULL`、自环 `run_link`、空斜堆节点、`time_slice=0`、`lab6_stride=0`、`lab6_priority=1`。扩展的运行时间、红黑树节点和定时器状态也初始化；分配 PCB 不得提前入队。

定时中断持续重设下一事件并增加 `ticks`，然后调用 `sched_class_proc_tick(current)`。`schedule` 关中断后记账、清除调度请求，把仍可运行的当前非 idle 进程入队，调用当前调度类选择和移除下一进程，空队列回退 idle，再执行上下文切换。

`wakeup_proc` 仅在状态发生变化时入队；重复唤醒不重复插入。睡眠定时器、kill 唤醒和回收必须互相配合。运行时间和毫秒时间使用 QEMU 10 MHz `rdtime` 的一致时基。

### Prompt

```text
在 proc.c 的 lab6 function1-1 位置扩展 alloc_proc，保留前序实验的全部初始化。
rq 置空，run_link 初始化为自环，lab6_run_pool 的父子指针清空，时间片和 stride 为0，priority为1。
扩展字段也要有确定初值，不能在 alloc_proc 内将进程加入运行队列。
在 trap.c 的 lab6 function1-2 位置保留其他中断分支和时钟重设，递增 ticks 后调用统一 tick 接口。
完成 sched.c 的新 schedule：在关中断临界区维护队列、状态、runs 和 proc_run。
idle 不入普通队列，睡眠和僵尸不重新入队，重复 wakeup 不得产生重复节点。
用可选 account 和 check_preempt 回调支持实际运行时间记账与策略相关唤醒抢占。
补充有界定时睡眠；按 rdtime 绝对期限唤醒，kill 取消定时节点后才允许回收 PCB。
验证初始 PCB、时钟驱动、主动 yield、睡眠唤醒、kill/wait 和最终内存恢复。
```

## 3. 功能模块二：Round Robin

### Spec

`RR_init` 建立空队列并设置有效片长；`RR_enqueue` 队尾插入，保留有效剩余片，无效或耗尽时重新分配；`RR_dequeue` 移除指定节点并恢复其自环；`RR_pick_next` 返回队首或 NULL；`RR_proc_tick` 消耗时间片并在耗尽时请求调度。

`run_link`、`rq` 与 `proc_num` 同步维护，重复入队或错误队列删除通过断言暴露。时间片不能减为负数后继续漏掉重新调度。算法导出为 `default_sched_class`。

### Prompt

```text
阅读 sched.h 的 sched_class/run_queue、proc.h 的调度字段及 list.h 的链表接口。
在 kern/schedule/default_sched.c 的 lab6 function2 位置实现 RR_init、RR_enqueue、RR_dequeue、
RR_pick_next 和 RR_proc_tick，并定义名为 RR_scheduler 的 default_sched_class。
队列只保存等待运行的进程；enqueue 用 list_add_before 追加到队尾，dequeue 用 list_del_init。
同时维护 proc->rq 与 rq->proc_num，检查重复入队、错误归属和计数下溢。
time_slice<=0 或超过最大值时重设，否则保留剩余片；pick 对空队列返回 NULL。
tick 仅递减正时间片，耗尽后设置 need_resched，由通用调度路径切换进程。
不得在时钟中断函数内硬编码 RR，不得让 idle 入队，不得改动原评分断言。
先验证空队列、顺序、非队首删除、边界片长与出队后自环，再运行原评分和 QEMU。
比较多个片长的响应、周转与切换次数，并讨论优先级 RR 和 SMP 所需的接口、锁与迁移约束。
```

## 4. 功能模块三：Stride

### Spec

进程按最小累计 pass 被选择；课程字段 `lab6_stride` 存储此累计值，每次增加与权重成反比的步长。`BIG_STRIDE=0x7fffffffU`；零权重按 1 处理，整数除法结果为 0 时采用步长 1。比较器返回严格的 -1/0/1，使用无符号模差的高位判序，同值按 PID 排序。

斜堆内键值不能直接改变后不修复。`pick_next` 先移出被选节点，再增加 pass 并插回，维持堆序，之后由框架统一 dequeue。新建和长期睡眠进程按当前虚拟基线重新加入，不能把早已失效的旧 pass 与活动集合直接作模差比较。

### Prompt

```text
在 kern/schedule/default_sched_stride.c 的 lab6 function3 位置实现完整 Stride 调度类。
实现 proc_stride_comp_f、stride_init/enqueue/dequeue/pick_next/proc_tick，导出 stride_sched_class。
用 skew_heap 管理可运行进程，比较器必须返回 -1/0/1；累计 pass 相同按 PID 打破平局。
用 uint32 差值的半范围规则处理回绕，BIG_STRIDE 取0x7fffffff，说明活动 pass 跨度的前提。
priority=0 时有效权重为1，超大 priority 时仍保证步长至少1。
选择当前最小 pass 后按 BIG_STRIDE/weight 增加；修改键前先移出，修改后重插，保持堆序。
enqueue/dequeue 同步维护 rq、堆父子指针、proc_num 和有效时间片。
新建或被唤醒进程重新定位到当前基线，避免长期睡眠后的回绕歧义。
默认启动选择 Stride，保留 SCHED=rr 的切换入口。
先验证多进程、非根删除、连续回绕、0和极大权重，再运行 priority 与统一起点的公平竞争负载。
证明固定可运行集合且完整消费等长片时，分配次数近似与权重成正比；说明提前 yield 的影响。
```

## 5. Challenge 1：其他基本策略和比较

### Spec

FIFO 与 SJF 不作时钟片耗尽抢占；SJF 按明确给定的 CPU burst 选择。SRTF 使用随运行时间递减的剩余声明值，并在更短任务就绪时重新选择。静态优先级选择较大的优先级，同优先级按就绪队列顺序轮转。MLFQ 使用三层、1/2/4 tick 配额，耗尽后降级，每 500 ms 提升；主动 yield 保留剩余配额。

比较输入、时间单位和指标必须明确。离散驱动直接调用正式 C 策略；QEMU 通过实际 CPU 服务预算运行同一组长短任务。等待时间由周转减服务得到；固定窗口里未运行任务的响应是右删失数据，不能将 -1 当作时间求平均。

### Prompt

```text
在统一 sched_class 框架中增加 FIFO、SJF、SRTF、静态优先级和三层 MLFQ，不为每种算法重写进程系统。
SJF/SRTF 使用显式 burst hint，并在报告中说明这是给定输入，不能宣称内核知道未来运行时间。
MLFQ 采用1/2/4 tick，片耗尽降级，每500ms提升；yield不能重新获得完整配额。
设计同时到达、分批到达、持续竞争和不同 RR 片长的测试，记录选择顺序、响应、等待、周转和切换。
离散驱动直接链接正式 C 源码；其 tick 是模型输入，不冒充 QEMU 或硬件性能测量。
QEMU 混合任务服务预算为300/30/60/20/90ms，统一释放后运行，由父进程汇总子进程结果。
CPU 服务和墙钟使用同一 rdtime 时基；检查服务不能大于首次运行后的实际间隔。
持续竞争分别计算等权公平度与按权重归一化后的公平度，说明各算法适用范围及饥饿条件。
```

## 6. Challenge 2：经典 CFS

### Spec

按实际执行增量计算 `vruntime += delta_exec*1024/weight`，并保留除法余数。红黑树以 `(vruntime,pid)` 排序；当前运行进程不留在树中。维护单调 `min_vruntime`，新进程和唤醒者按基线定位。目标延迟为 120 ms，最小运行粒度为 10 ms，预算随总权重和可运行实体数计算。

tick、schedule、CPU 查询及优先级改变前均要结算已消耗的实际时间。不能按被选择一次就增加固定值，不能因频繁 yield 漏计不足一个 tick 的运行。此任务实现经典 CFS 核心机制，和 Linux 6.5 文档及 `fair.c` 对照。

### Prompt

```text
阅读 Linux 6.5 的 sched-design-CFS 与 kernel/sched/fair.c，提取经典 vruntime、公平权重、
红黑树最左选择、min_vruntime、目标延迟、最小粒度和唤醒抢占机制。
在 ucore 中实现这些机制，使用独立、可测试的内嵌红黑树，不动态分配队列节点。
实际运行时间按 rdtime 在统一框架边界累计，CFS 用 delta_exec*1024/weight 更新 vruntime。
整数余数跨调用保留，权重改变前按旧权重结算；新实体和睡眠唤醒不能凭旧0值获得无限补偿。
当前任务在运行时移出树，更新键后再插入；维护最左节点、实体数、总权重和单调最小虚拟时间。
按120ms目标延迟、10ms最小粒度和相对权重计算预算，支持粒度约束下的重新调度。
先检查红黑树颜色、黑高、排序与父指针，再检查等权、加权、短片余数和唤醒定位。
在 QEMU 中比较 CPU-bound 与每1ms yield 的进程，使用实际 CPU 服务时间解释公平性。
报告区分 ucore 实现与 Linux 的 nice 映射、组调度、SMP、纳秒统计和当前内核后续演进。
```

## 7. 验证、问题修复与报告

### Prompt

```text
用课程原 make grade，保留原测试断言；测试 hook 只注入临时构建副本。
同时检查程序完成位置、按 PID 记录的用户行、退出码、预期访存异常、全部进程退出与内存恢复。
不能只因 QEMU 返回0、出现pass或正常关机就判定成功。
验证器先覆盖缺少工作进程、错误退出码、提前panic、超时、错误策略、资源泄漏和不公平分配拒绝。
程序/策略切换后检查实际执行对象，包含已有镜像时间戳提前120秒的情形。
在 GCC13 和 GCC15 上运行原评分、全部用户程序与策略矩阵，定量负载重复3次，保留版本、
源码与镜像关联记录，检测测试期间源码是否改变。计时运行串行执行。
发现错误先保存失败证据，定位根因后修正，不修改验收目标来掩盖问题。
正式报告回答全部截图问题，以实际实现和测量为依据；完整Prompt另存本文件。
运行图像必须由系统/应用直接捕获，不用图形脚本重画终端。
交付前应用 lab-report-final-edit，实验缺项和交付状态写独立说明。
```

本次实际修订涉及 `sync.h` 的直接依赖、评分的过早时钟终止、GDB 路径、程序选择与构建配置的关系、时间基准一致性、未启动任务的统计，以及 `priority` 延迟函数的初值。各项原因、修复与原始记录在正式报告和要求对应表中说明。
