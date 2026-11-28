#!/usr/bin/env python3
"""Trace one real guest getpid ecall/sret with guest and host GDBs.

Run on Linux/WSL from a built Lab5 checkout. This tool does not rebuild the
kernel, change system ptrace policy, or replace the installed QEMU.
"""

import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import select
import signal
import socket
import subprocess
import time


class GDB:
    def __init__(self, executable, log):
        self.log = open(log, "w", encoding="utf-8")
        self.proc = subprocess.Popen(
            [executable, "--quiet", "--nx"], stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, bufsize=0,
            env={**os.environ, "DEBUGINFOD_URLS": "", "LC_ALL": "C"},
        )
        self.buffer = b""
        self.read()
        self.command("set pagination off")
        self.command("set confirm off")
        self.command("set print pretty on")
        self.command("set debuginfod enabled off")
        self.command("add-auto-load-safe-path /usr/lib/x86_64-linux-gnu/libthread_db.so.1")

    def send(self, command):
        self.log.write("\n(gdb) " + command + "\n")
        self.log.flush()
        self.proc.stdin.write((command + "\n").encode())
        self.proc.stdin.flush()

    def read(self, timeout=60):
        deadline = time.monotonic() + timeout
        while b"(gdb) " not in self.buffer:
            if time.monotonic() >= deadline:
                raise TimeoutError("GDB did not stop: " + self.buffer.decode(errors="replace")[-3000:])
            ready, _, _ = select.select([self.proc.stdout], [], [], min(1, deadline-time.monotonic()))
            if ready:
                data = os.read(self.proc.stdout.fileno(), 65536)
                if not data:
                    raise RuntimeError("GDB exited: " + self.buffer.decode(errors="replace"))
                self.buffer += data
        output, self.buffer = self.buffer.split(b"(gdb) ", 1)
        text = output.decode(errors="replace")
        self.log.write(text)
        self.log.flush()
        return text

    def command(self, command, timeout=60):
        self.send(command)
        return self.read(timeout)

    def interrupt(self):
        self.proc.send_signal(signal.SIGINT)
        return self.read()

    def close(self):
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(3)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        self.log.close()


def disassemble(file):
    return subprocess.check_output(
        ["/usr/bin/riscv64-unknown-elf-objdump", "-d", str(file)], text=True
    )


def instruction_addresses(disassembly, mnemonic):
    return [int(m.group(1), 16) for m in re.finditer(
        r"^\s*([0-9a-f]+):\s+[0-9a-f]+\s+" + mnemonic + r"\b", disassembly, re.M
    )]


def sha256(file):
    return hashlib.sha256(Path(file).read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    debug_dir = Path.home()/".local/src/lab5-qemu-debug"
    parser.add_argument("--qemu", default=str(debug_dir/"build/qemu-system-riscv64"))
    parser.add_argument("--source", default=str(debug_dir/"qemu-8.2.2"))
    parser.add_argument("--user", default="hello")
    parser.add_argument("--out", default="report/evidence/debug")
    args = parser.parse_args()
    root = Path(__file__).resolve().parent.parent
    os.chdir(root)
    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    kernel, image, user = root/"bin/kernel", root/"bin/ucore.img", root/f"obj/__user_{args.user}.out"
    for file in [Path(args.qemu), kernel, image, user]:
        if not file.exists():
            raise FileNotFoundError(file)
    ecall_addresses = instruction_addresses(disassemble(user), "ecall")
    kernel_disassembly = disassemble(kernel)
    trapret = kernel_disassembly.split("<__trapret>:", 1)[1].split("\n\n", 1)[0]
    sret_addresses = instruction_addresses(trapret, "sret")
    assert ecall_addresses and len(sret_addresses) == 1
    source = Path(args.source).resolve()
    metadata = {
        "time": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
        "qemu": args.qemu,
        "qemu_version": subprocess.check_output([args.qemu, "--version"], text=True).splitlines()[0],
        "kernel_sha256": sha256(kernel), "image_sha256": sha256(image),
        "user_sha256": sha256(user), "user": args.user,
        "ecall_candidates": [hex(x) for x in ecall_addresses],
        "sret": hex(sret_addresses[0]), "stages": [],
    }
    (out/"metadata.json").write_text(json.dumps(metadata, indent=2), encoding="utf-8")
    host = guest = qemu = None
    serial_log = open(out/"serial.log", "w", encoding="utf-8")

    def stage(name, data):
        metadata["stages"].append({"name": name, "output": data})
        (out/"metadata.json").write_text(json.dumps(metadata, indent=2), encoding="utf-8")
        print(name, flush=True)

    try:
        host = GDB("/usr/bin/gdb", out/"host-gdb.log")
        guest = GDB("/usr/bin/gdb-multiarch", out/"guest-gdb.log")
        with socket.socket() as reservation:
            reservation.bind(("127.0.0.1", 0))
            port = reservation.getsockname()[1]
        libc = ctypes.CDLL(None)

        def allow_debugger():
            # Linux PR_SET_PTRACER: authorize this one GDB, not every process.
            if libc.prctl(0x59616D61, host.proc.pid, 0, 0, 0) != 0:
                os._exit(120)

        qemu_args = [
            args.qemu, "-machine", "virt", "-m", "128M", "-smp", "1",
            "-nographic", "-bios", "default", "-kernel", str(image),
            "-S", "-gdb", f"tcp:127.0.0.1:{port}",
        ]
        qemu = subprocess.Popen(qemu_args, stdin=subprocess.DEVNULL,
            stdout=serial_log, stderr=subprocess.STDOUT, preexec_fn=allow_debugger)
        time.sleep(0.5)
        if qemu.poll() is not None:
            raise RuntimeError("QEMU exited; see serial.log")
        host.command("file " + args.qemu)
        host.command("directory " + str(source))
        host.command("attach " + str(qemu.pid))
        stage("host_attached", host.command("info threads"))
        host.send("continue")
        guest.command("file " + str(kernel))
        guest.command("set architecture riscv:rv64")
        guest.command("target remote 127.0.0.1:" + str(port))
        guest.command("add-symbol-file " + str(user))
        for address in ecall_addresses:
            guest.command(f"hbreak *{address:#x} if $a0 == 18")
        guest.send("continue")
        stopped = guest.read(120)
        if not re.search(r"Breakpoint|breakpoint", stopped):
            raise RuntimeError("Did not stop before the selected getpid ecall: " + stopped)
        before = guest.command("x/i $pc") + guest.command(
            'printf "pc=%#lx a0=%ld a1=%#lx sstatus=%#lx sscratch=%#lx\\n", $pc, $a0, $a1, $sstatus, $sscratch')
        stage("guest_before_ecall", before)
        address = int(re.search(r"pc=(0x[0-9a-f]+)", before).group(1), 16)
        guest.command("delete breakpoints")
        guest.command(f"hbreak __alltraps if $scause == 8 && $sepc == {address:#x}")
        host.interrupt()
        # Changing the guest breakpoint set invalidates affected TBs. Explicit
        # guest boundary breakpoints avoid stepping across a complete syscall.
        host.command("break trans_ecall")
        host.send("continue")
        guest.send("continue")
        stage("host_translate_ecall", host.read())
        stage("host_translate_ecall_context", host.command("bt 6") + host.command("p/x ctx->base.pc_next"))
        host.command("delete breakpoints")
        host.command("break riscv_cpu_do_interrupt if cs->exception_index == 8")
        host.send("continue")
        stage("host_deliver_ecall", host.read())
        stage("host_deliver_ecall_context", host.command("bt 6") + host.command("p cs->exception_index")
            + host.command("set $rv = (RISCVCPU *)cs") + host.command("p $rv->env.priv")
            + host.command("p/x $rv->env.pc") + host.command("p/x $rv->env.medeleg"))
        host.command("finish")
        stage("host_after_ecall_delivery", host.command("p $rv->env.priv")
            + host.command("p/x $rv->env.sepc") + host.command("p/x $rv->env.scause")
            + host.command("p/x $rv->env.pc") + host.command("p/x $rv->env.mstatus"))
        host.command("delete breakpoints")
        host.send("continue")
        stage("guest_after_ecall", guest.read())
        stage("guest_after_ecall_context", guest.command("info registers pc sepc scause sstatus sscratch"))
        guest.command(f"hbreak *{sret_addresses[0]:#x} if $sepc == {address+4:#x} && ($sstatus & 0x100) == 0")
        guest.send("continue")
        stage("guest_before_sret", guest.read())
        stage("guest_before_sret_context", guest.command("x/i $pc") + guest.command(
            'printf "pc=%#lx a0=%ld sepc=%#lx sstatus=%#lx sscratch=%#lx\\n", $pc, $a0, $sepc, $sstatus, $sscratch'))
        guest.command("delete breakpoints")
        guest.command(f"hbreak *{address+4:#x}")
        host.interrupt()
        host.command("break trans_sret")
        host.send("continue")
        guest.send("continue")
        stage("host_translate_sret", host.read())
        stage("host_translate_sret_context", host.command("bt 6") + host.command("p/x ctx->base.pc_next"))
        host.command("delete breakpoints")
        host.command("break helper_sret")
        host.send("continue")
        stage("host_execute_sret", host.read())
        stage("host_before_sret_context", host.command("bt 6") + host.command("p env->priv")
            + host.command("p/x env->sepc") + host.command("p/x env->mstatus")
            + host.command("p env->gpr[10]"))
        host.command("set $rv_env = env")
        # JIT code is not a normal C caller; finish can follow a longjmp and
        # overrun the desired boundary. Stop inside helper_sret before return.
        helper_lines = (source/"target/riscv/op_helper.c").read_text().splitlines()
        helper_start = next(i for i, line in enumerate(helper_lines) if "target_ulong helper_sret(" in line)
        return_line = next(i+1 for i in range(helper_start, len(helper_lines)) if "return retpc;" in helper_lines[i])
        stage("host_sret_helper_return", host.command(f"until {return_line}"))
        stage("host_after_sret_context", host.command("p $rv_env->priv")
            + host.command("p/x $rv_env->mstatus") + host.command("p/x retpc"))
        host.command("delete breakpoints")
        host.send("continue")
        stage("guest_after_sret", guest.read())
        final = guest.command("x/3i $pc") + guest.command(
            'printf "pc=%#lx a0=%ld sstatus=%#lx sscratch=%#lx\\n", $pc, $a0, $sstatus, $sscratch')
        stage("guest_returned_to_user", final)
        match = re.search(r"pc=(0x[0-9a-f]+) a0=(-?[0-9]+)", final)
        assert match and int(match.group(1), 16) == address+4 and int(match.group(2)) > 0, final
        host.interrupt()
        host.command("detach")
        guest.command("detach")
        try:
            qemu.wait(10)
        except subprocess.TimeoutExpired:
            pass
        metadata["result"] = "PASS: ecall U->S and sret S->U observed by both GDBs"
        stage("complete", metadata["result"])
        return 0
    except Exception as error:
        metadata["result"] = "FAIL: " + repr(error)
        stage("failed", metadata["result"])
        raise
    finally:
        for debugger in [guest, host]:
            if debugger is not None:
                debugger.close()
        if qemu is not None and qemu.poll() is None:
            qemu.terminate()
            try:
                qemu.wait(3)
            except subprocess.TimeoutExpired:
                qemu.kill()
        serial_log.close()


if __name__ == "__main__":
    raise SystemExit(main())
