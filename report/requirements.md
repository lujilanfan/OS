# Lab6 要求与交付物对应

要求来源为 lab6 的 `实验要求/1—5.png` 和 `实验要求/实验讲解/1—7.png`，共 12 张。`requirements-images/` 保存相同原始字节的副本。正式报告为 [report.md](report.md)，完整执行规格为 [prompt.md](prompt.md)。

## 原始图像覆盖

| 原始材料 | 主要内容 | 对应位置 |
| --- | --- | --- |
| [1.png](requirements-images/1.png) | 调度机制、RR、Stride 实验目标 | 报告第一、三、四节 |
| [2.png](requirements-images/2.png) | 框架与策略分离、初始化绑定 | 报告 2.2—2.5 |
| [3.png](requirements-images/3.png) | 三功能模块、全部理解题、两项 Challenge | 下表逐项对应 |
| [4.png](requirements-images/4.png) | 项目结构、PCB、斜堆、系统调用和测试程序 | `code/`；报告第二—六节 |
| [5.png](requirements-images/5.png) | Markdown、整体逻辑、核心函数、Spec/Prompt、Bug、原理、Git 与注释 | 报告第一—十节、prompt、仓库结构 |
| [讲解1](requirements-images/explanations/1.png) | 进程状态与生命周期 | 报告 2.3、2.4、九；`proc.c` |
| [讲解2](requirements-images/explanations/2.png) | 主动与被动调度、用户返回边界 | 报告 2.4 流程图、三、九 |
| [讲解3](requirements-images/explanations/3.png) | `sched_class`、`run_queue` 与 PCB | 报告 2.1—2.3；`sched.[ch]` |
| [讲解4](requirements-images/explanations/4.png) | RR 五接口、队列和片长 | 报告第三节；`default_sched.c` |
| [讲解5](requirements-images/explanations/5.png) | Stride 基本规则、差值上界与 BIG_STRIDE 问题 | 报告 4.3—4.5 |
| [讲解6](requirements-images/explanations/6.png) | 斜堆操作、模差比较和接口衔接 | 报告 4.2、4.4；`default_sched_stride.c` |
| [讲解7](requirements-images/explanations/7.png) | priority 输出示例及环境波动 | 报告 5.4、八；真实日志中的 `priority` 数据另行采集 |

## 任务逐项对应

| 要求 | 实现或分析 | 验证依据 |
| --- | --- | --- |
| 补回 Lab2/3/4/5 前置实现 | `code/kern/mm/`、`process/`、`trap/`、`syscall/` 等 | 两编译器 24 用户程序与 `--extra` 分配失败/COW 检查 |
| Lab6 `alloc_proc` 更新，保留旧初始化 | `code/kern/process/proc.c` 的 `function1-1` | 临时副本 `[Verify PCB]` 断言、队列测试和真实进程创建 |
| 初始化 rq/run_link/time_slice/斜堆/stride/priority，不提前入队 | `alloc_proc`、`wakeup_proc` | PCB 断言、归属与重复节点检查 |
| 时钟保持重设、计数，统一调用 tick | `code/kern/trap/trap.c` 的 `function1-2` | `schedcheck`、`spin`、各策略混合负载 |
| 调度类所有函数指针作用及调用时机 | 报告 2.2、2.4 | 与实际 `sched.c` 调用点对应 |
| Lab5/6 运行队列差异及链表/堆需求 | 报告 2.3 | Lab5 原 `sched.h/sched.c` 与 Lab6 对照 |
| `sched_init/wakeup_proc/schedule` 的变化 | 报告 2.4、2.5、三 | QEMU 实际类名、唤醒、退出和回收 |
| 启动至调度初始化的完整顺序 | 报告 2.4 | `kern_init`、`sched_init`、`proc_init` 源码 |
| 完整调度流程图、need_resched | 报告 2.4 Mermaid 图 | tick、Trap 返回、schedule、proc_run 路径 |
| 添加或切换调度策略的方法 | 报告 2.5；SCHED 构建参数 | `test_build_switch.py`、实际类名检查 |
| RR 全部接口与 default_sched_class | `code/kern/schedule/default_sched.c` 的 `function2` | 原评分、宿主机边界测试、RR QEMU 运行 |
| RR 空队列、重复入队、归属、计数和无效片 | 同上；队列不变量断言 | `test_rr_stride.c` |
| RR 完整 Prompt、链表及边界解释 | 报告 3.1、`prompt.md` 第三节 | 与最终实现一致 |
| 比较 Lab5/6 中同名不同实现函数 | 报告 2.4 比较 schedule | 旧进程表扫描与新运行队列路径 |
| 展示 make grade 与 QEMU 调度现象 | 报告 3.2、5.4、八；运行图像 | `final-grade-*`、`final-matrix-*`、正常 QEMU 原始输出 |
| RR 优缺点和片长影响 | 报告 3.2、5.3 | 同一混合负载的五种片长 |
| 优先级 RR Prompt 和多核扩展思考 | 报告 3.3 | 优先级类实现、单 hart 保护条件的分析 |
| Stride 比较、入出队、选择、tick 和导出类 | `code/kern/schedule/default_sched_stride.c` 的 `function3` | 原评分、回绕与任意删除测试、真实 priority |
| 溢出、零优先级、空队列和同步状态 | 报告 4.2—4.4；策略源码 | `test_rr_stride.c`、连续回绕分配 |
| 在初始化中实际选用 Stride | `SCHED=stride` 默认映射；`sched_init` | 正常 QEMU 类名与 manifest |
| Stride 完整 Prompt 和生成结果分析 | 报告 4.1—4.5、prompt 第四节 | 接口、斜堆、回绕与公平实验 |
| 比例分配理由 | 报告 4.5 | 有界 pass 推导、固定片分配与实际服务对照 |
| pass 极差上界的证明 | 报告 4.3 | 对最小元素更新的归纳证明 |
| 32 位 BIG_STRIDE 取值 | 报告 4.4 | 严格半范围与 `0x7fffffff` |
| Challenge 1 多算法和定量比较 | FIFO、SJF、SRTF、静态优先级、MLFQ | 三类离散负载、片长变化、各策略 QEMU 混合任务 |
| Challenge 1 适用范围 | 报告 5.5 | 队头等待、短任务抢占、饥饿和公平目标分析 |
| Challenge 2 CFS 学习与实现 | `sched_cfs.c`、`libs/rbtree.[ch]` | 红黑树不变量、短片记账、唤醒、加权及 yield 对照 |
| 整体逻辑、核心函数和模块 Spec/Prompt | 报告第一—六节；完整 prompt | 最终文件及命令入口 |
| 实际 Bug 和修复 | 报告第七节 | 原始失败、回归和修订后运行记录 |
| 实验知识点与 OS 原理含义、联系和差异 | 报告第九节 | 具体实现与原理逐项对应 |
| 原理中重要但未在本实验展开的部分 | 报告第九节 | 实时期限、PI、多核/NUMA、组调度和设备等待 |
| 注释保留 lab 标记、替换 YOUR CODE 为学号 | `code/kern/` | 最终源码扫描 |
| 小组 lab6 分支、code/report/prompt/images | 仓库根的 `code/` 和 `report/` | Git 交付回执、目录核对 |

## 结果入口

- `final-grade-gcc13-console.log`、`final-grade-gcc15-console.log`：课程评分；对应 `*-serial.log` 为客体输出。
- `final-users-gcc13-summary.json`、`final-users-gcc15-summary.json`：全部用户程序、预期异常、退出与回收；manifest 记录 `--extra` 的分配失败与 COW 检查。
- `final-matrix-gcc13-summary.json`、`final-matrix-gcc15-summary.json`：各策略输入、重复次数、实测值及每次日志路径。
- `final-host-tests.log`：RR、Stride、红黑树及其他策略的宿主机行为测试。
- `persistence-regression/green-tests.log`：验证器 12 项回归，包含失败保留和瞬时文件占用处理。
- `model-results.csv`、`model-manifest.json`：同源策略代码的离散驱动结果及条件。
- `build-switch-summary.json`：程序和策略切换；旧镜像时间戳提前 120 s。
- `source-provenance.json`、`original-lab6.zip`：课程原始骨架及来源。
- `acceptance-receipt.json`：最终编译器、阶段命令和源码一致性记录。
- `git-delivery.json`：Git 提交与远端分支回执。

原始要求的示例数值和 EOT/panic 结尾不作为本机结果。正式报告中展示的是本次运行与定量比较；历史失败只在问题分析的对应语境引用。
