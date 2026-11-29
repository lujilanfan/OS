# Lab6：进程调度

2026 版 RISC-V ucore Lab6。默认采用 Stride，另实现 RR、FIFO、SJF、SRTF、静态优先级、MLFQ 和经典 CFS。

- [正式实验报告](report/report.md)
- [完整 Spec 与 Prompt](report/prompt.md)
- [要求对应表](report/requirements.md)
- [交付核对说明](report/交付核对说明.md)
- [源码](code/)

在 WSL Ubuntu 中进入本目录，执行：

```sh
make -j4
make qemu
make grade
make test
```

默认用户程序为 `priority`。切换算法和用户程序时，先指定同一组 `SCHED` 参数构建，再运行：

```sh
make -C code SCHED=rr build-schedbench
make -C code SCHED=rr qemu
make -C code SCHED=cfs build-yieldbench
make -C code SCHED=cfs qemu
```

`SCHED` 支持 `rr`、`stride`、`fifo`、`sjf`、`srtf`、`priority`、`mlfq`、`cfs`。`QUANTUM=5` 表示 RR/Stride 的名义时间片为 5 个 100 Hz tick。MLFQ 和 CFS 使用各自的配额规则。

完整复核入口：

```sh
python3 code/tools/test_build_switch.py
python3 code/tools/benchmark_schedulers.py
python3 code/tools/verify_lab6.py --extra --prefix local-users
python3 code/tools/verify_lab6.py --matrix --repeat 3 --prefix local-matrix
python3 code/tools/verify_acceptance.py
```

最后一条命令使用本机已安装的 GCC 13 和 GCC 15 路径，适用于当前计算机。换机时可通过 `GCCPREFIX` 指定工具链，再分别执行 `make grade` 与 `verify_lab6.py`。所需工具包括 GNU Make、Python 3、`riscv64-unknown-elf-*`、`qemu-system-riscv64` 和 `gdb-multiarch`。CMake 入口调用同一份 Makefile，可用 `cmake -S code -B build` 配置。

调度比较包含两种数据：`report/evidence/model-results.csv` 来自直接链接正式 C 策略代码的离散 tick 驱动；QEMU 的 CPU 服务、响应与周转测量保存在 `final-matrix-*` 日志及汇总中。两种条件分别在报告中说明。
