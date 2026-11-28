# Lab5：用户进程与系统调用

本目录实现 RISC-V ucore 用户进程、系统调用、ELF 装载、进程复制与退出等待，并增加 COW 和双重 GDB 调试实验。

- [实验报告](report/report.md)
- [规格与提示词](report/prompt.md)
- [COW 设计与状态转换](report/cow-design.md)
- [宿主与客体双重 GDB 分析](report/debug-gdb.md)
- [实验要求逐项核对](report/requirements.md)
- [实验记录与复现入口](实验记录.md)

在 WSL Ubuntu 中进入本目录，安装并配置 `riscv64-unknown-elf-gcc`、`qemu-system-riscv64`、`make`、`python3` 后运行：

```sh
make -j4
make qemu
make grade
python3 tools/verify_lab5.py --extra --prefix local-users
```

最终复核中，GCC 13.2.0 和 15.1.0 的原评分均为 130/130，全部 17 个用户程序及 COW、权限、分配失败附加测试在两版本下均通过。最终日志入口见[实验记录](实验记录.md)。

默认运行 `hello`。切换用户程序后使用 `make build-cowtest` 或 `make build-exectest`，随后执行 `make qemu`。验证器在独立临时目录构建，原评分与追加测试均不会向正式内核加入测试入口。

双重 GDB 使用 `gdb`、`gdb-multiarch` 与带调试信息的 QEMU：

```sh
bash tools/debug_lab5_prepare.sh
make clean
make -j4 build-hello
python3 tools/debug_lab5.py
```

原始运行输出存放于 `report/evidence/`。其中预期非法访存由内核终止对应用户进程；`divzero` 检查 RISC-V 整数除零的返回值，`softint` 的旧 x86 指令未启用，各项覆盖含义见实验报告。
