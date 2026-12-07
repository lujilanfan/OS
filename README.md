# Lab5：用户进程与系统调用

本目录实现 RISC-V ucore 用户进程、系统调用、ELF 装载、进程复制与退出等待，并增加 COW 和双重 GDB 调试实验。

- [实验报告](report/report.md)
- [规格与提示词](report/prompt.md)
- [COW 设计与状态转换](report/cow-design.md)
- [宿主与客体双重 GDB 分析](report/debug-gdb.md)
- [双 GDB 精简操作指南](Lab5_双GDB调试实验指导.md) / [TXT 速查](Lab5_双GDB调试实验指导.txt)
- [本次三终端交互记录](report/evidence/manual-debug-20261206/README.md)
- [双 GDB 调试演示视频](双GDB调试演示视频.mp4)（播放说明见下文）
- [实验要求逐项核对](report/requirements.md)
- [实验记录与复现入口](实验记录.md)

在 WSL Ubuntu 中进入本目录，安装并配置 `riscv64-unknown-elf-gcc`、`qemu-system-riscv64`、`make`、`python3` 后运行：

```sh
make -j4
make qemu
make grade
python3 tools/verify_lab5.py --extra --prefix local-users
```

2026 年 11 月实现复核中，GCC 13.2.0 和 15.1.0 的原评分均为 130/130，全部 17 个用户程序及 COW、权限、分配失败附加测试在两版本下均通过。最终日志入口见[实验记录](实验记录.md)。

默认运行 `hello`。切换用户程序后使用 `make build-cowtest` 或 `make build-exectest`，随后执行 `make qemu`。验证器在独立临时目录构建，原评分与追加测试均不会向正式内核加入测试入口。

三终端调试按[精简操作指南](Lab5_双GDB调试实验指导.md)或[TXT 速查](Lab5_双GDB调试实验指导.txt)执行：A 启动 make debug，B 使用 make gdb 停在 getpid 的 ecall，C 附加 QEMU 观察翻译函数和 sret helper。当前终端的 guest 为 SiFive GDB 10.1，指南保留解决压缩断点读取问题的会话设置。

2026 年 12 月 6 日整理的手动交互中，ecall 为 `0x800092`，用户返回为 `0x800096`，返回 PID 为 2，helper 的 priv 从 1 变为 0；hello 和内存检查通过，空闲页前后均为 31553。记录来源和终端转写见[本次调试记录](report/evidence/manual-debug-20261206/README.md)。

前期自动协调工具仍保留在 `tools/debug_lab5.py`，独立 QEMU 准备工具为 `tools/debug_lab5_prepare.sh`。现有环境的演示不需要重新构建调试器；源码分析及历史观察见 `report/debug-gdb.md`。

原始运行输出存放于 `report/evidence/`。其中预期非法访存由内核终止对应用户进程；`divzero` 检查 RISC-V 整数除零的返回值，`softint` 的旧 x86 指令未启用，各项覆盖含义见实验报告。

## 双 GDB 调试演示视频

[观看或下载：双 GDB 调试演示视频](双GDB调试演示视频.mp4)

**播放说明：** 视频前 1 分钟（`00:00–01:00`）似乎存在问题，在很多播放器中无法正常播放；从 `01:00` 开始可正常播放。调试主体部分集中在 `01:00–04:00`，因此不影响整体演示。建议直接跳到 `01:00` 开始观看。
