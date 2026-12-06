# 本次三终端调试记录

整理日期：2026-12-06。来源为用户在本次对话中提供的成功调试交互。终端输出本身没有绝对时间戳，本目录日期表示整理日期。

## 文件与转写范围

- [terminal-a.txt](terminal-a.txt)：终端 A 的启动命令、固件版本、内核初始化和 hello、内存回收输出；省略 OpenSBI 标识图及部分固件设备介绍。
- [terminal-b.txt](terminal-b.txt)：终端 B 从 make gdb、加载符号到返回用户态、detach 的交互；省略 GDB 的版权和帮助横幅。
- [terminal-c.txt](terminal-c.txt)：终端 C 从附加 QEMU、翻译断点、helper 状态到正常退出的交互；省略 GDB 的版权和帮助横幅。
- [observations.json](observations.json)：从上述文本提取的版本、地址、返回值和资源恢复结果。
- [ai-interaction.md](ai-interaction.md)：真实交互中的问题、分析修正及采用措施，属于节选整理，不是完整逐字对话。

这些是从用户消息转写的终端记录，不是由自动化脚本在本目录重新运行生成的日志文件。仅去除消息中的 Markdown 转义、`&#x20;` 空格和显示版式；保留命令顺序与数值。没有将其他运行的程序摘要、CSR 或调用栈补进本次输出，也未补造终端图像。

## 本次结果

| 检查点 | 观察 |
| --- | --- |
| 环境 | QEMU 8.2.2；OpenSBI v1.3.1；guest SiFive GDB 10.1；host Ubuntu GDB 15.1；单 hart、128 MiB |
| 用户 ecall | PC `0x800092`，a0 为调用号 18 |
| 内核返回 | sret 地址 `0xffffffffc0200dae`，a0 为 PID 2，sepc 为 `0x800096` |
| QEMU 返回 | helper_sret 中 priv 从 1 变为 0 |
| 用户后继 | PC `0x800096`，a0 为 2 |
| 程序结束 | hello pass；全部用户进程退出；空闲页 `31553 → 31553`；内存检查通过；QEMU 正常退出 |

当前未记录本次实际运行镜像的 SHA-256 或独立采集的时钟时间，因此不从当前磁盘产物反向填写。早期自动运行资料保留在 `../final-debug/`，其地址、页数和扩展观察单独解释。
