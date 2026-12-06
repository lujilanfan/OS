# Lab5 双 GDB 精简操作指南

沿用老师的三终端方法，只跟踪 hello 的一次 getpid。适用于本机已构建的 hello、QEMU 8.2.2 调试版和 make gdb 实际启动的 SiFive GDB 10.1。

| 终端 | 用途 |
| --- | --- |
| A | make debug，显示程序输出 |
| B | make gdb，调试 ucore 和用户程序 |
| C | sudo gdb，调试 QEMU |

本次先让 B 停在 ecall，再启动 C，减少终端切换，也避免连接时 QEMU 被 C 暂停。以下供新一轮演示使用，当前正在运行的调试不必重启。命令末尾均不加反斜杠。

## 准备：三个终端进入 Lab5

**A、B、C：各自在 PowerShell 中执行一次；已在 Ubuntu 中则跳过。**

```powershell
wsl -d Ubuntu-24.04
```

**A、B、C：各自在 Ubuntu 命令行进入目录；已在该目录则跳过。**

```bash
cd /mnt/e/LiXiaojianPersonalFolders/大学/学业/课内/大三上/操作系统/lab/lab5
```

## 1. A 启动，B 停在用户 ecall

**A · Ubuntu 命令行：**

```bash
make debug QEMU=~/.local/src/lab5-qemu-debug/build/qemu-system-riscv64
```

这个 QEMU 参数保留：本机默认版本缺少后面所需的源码调试符号。A 后续不再输入命令。

**B · Ubuntu 命令行：**

```bash
make gdb
```

等 B 显示目标当前 PC 和 `(gdb)`，再输入：

**B · `(gdb)`：**

```gdb
set remotetimeout unlimited
set riscv use-compressed-breakpoints off
add-symbol-file obj/__user_hello.out
```

如询问是否加载符号，输入 `y`。前两条分别避免双 GDB 等待超时、解决 GDB 10.1 的 `0x800080` 读取错误，只影响当前会话。

**B · 符号加载完成后的 `(gdb)`：**

```gdb
thbreak user/libs/syscall.c:16 if $a0 == 18
c
```

确认断点设置成功后再执行 c。等 B 命中断点后，输入：

**B · `(gdb)`，当前停在用户 ecall：**

```gdb
x/i $pc
i r a0
set $retpc = $pc + 4
thbreak kern/trap/trapentry.S:127 if $sepc == $retpc
```

应看到 ecall、`a0=18`。最后两条保存返回地址，并提前设好这次调用的 sret 断点。B 暂停在这里，接下来操作 C。

## 2. C 观察 QEMU 翻译 ecall

**C · Ubuntu 命令行：**

```bash
sudo gdb -p $(pgrep -n qemu-system-ris)
```

如提示 sudo 密码，输入 Ubuntu 密码；如询问是否启用 debuginfod，输入 `n`。本次只运行这一组 QEMU。

**C · 出现 `(gdb)` 后：**

```gdb
tbreak trans_ecall
c
```

**等 C 显示 Continuing，再在 B 的 `(gdb)` 输入：**

```gdb
si
```

**C · 命中 trans_ecall 后的 `(gdb)`：**

```gdb
list
c
```

源码中的 `generate_exception` 生成异常处理代码。后续执行时，QEMU 交付异常，ucore 进入内核并处理 getpid。C 保持运行，等 B 重新出现 `(gdb)`。

## 3. B 运行到 sret，检查系统调用结果

**B · `(gdb)`：**

```gdb
c
```

等 B 停在 `kern/trap/trapentry.S:127` 的 sret 后，输入：

**B · `(gdb)`：**

```gdb
i r a0 sepc
```

应看到 `a0=2`，即 getpid 的返回值；sepc 为原 ecall 地址加 4。B 保持暂停，接下来操作 C。

## 4. C 观察 QEMU 处理 sret

**先在 C 按一次 Ctrl+C，等 C 出现 `(gdb)`，再输入：**

```gdb
tbreak trans_sret
c
```

**等 C 显示 Continuing，再在 B 的 `(gdb)` 输入：**

```gdb
si
```

**C · 命中 trans_sret 后的 `(gdb)`：**

```gdb
list
tbreak helper_sret
c
```

源码中的 `gen_helper_sret` 生成 helper 调用，`exit_tb` 退出当前翻译块。

**C · 命中 helper_sret 后的 `(gdb)`：**

```gdb
set $env = env
p $env->priv
finish
p $env->priv
c
```

两次 priv 应为 **1、0**，表示 S 态返回 U 态。finish 后本机可能停在 cpu_exec_setjmp 附近，按上面的顺序继续即可。C 停住时 B 等待属于正常现象。

## 5. B 确认返回用户态，结束

等 B 重新出现 `(gdb)`，输入：

**B · `(gdb)`：**

```gdb
i r pc a0
detach
```

PC 应等于此前保存的 `$retpc`（本次为 `0x800096`），`a0=2`，即返回 ecall 后一条用户指令。随后 A 输出 `hello pass.` 和 `init check memory pass.`，QEMU 正常退出，展示结束。

## 配合源码说明这几句话即可

- ecall 把请求交给内核；本例 a0 从调用号 18 变为返回值 2，sepc 加 4 后由 sret 返回用户态。
- trans 函数生成 TCG 中间操作，随后生成宿主代码执行；helper 执行时更新模拟 CPU 状态。本次看到的指令翻译与上次实验的虚拟地址到物理地址转换不同，二者分别涉及 TB 和 TLB。
- 记录实际遇到的远程连接等待、GDB 10.1 断点错误及其解决过程，作为 AI 辅助调试记录。

此精简流程已用本机 GDB 10.1 实测通过。未修改项目代码、Makefile、脚本或环境配置。
