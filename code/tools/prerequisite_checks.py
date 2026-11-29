#!/usr/bin/env python3
"""Lab5 behavior checks reused by Lab6, with per-process output observation.

The temporary kernel observes exit codes and buffers putc output per process.
The lab kernel and original grader assertions in the working directory are unchanged.
"""
import argparse
from collections import Counter
from datetime import datetime, timezone
import hashlib
import itertools
import json
import os
from pathlib import Path
import platform
import re
import shlex
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PROGRAM_MARKERS = {
    'badarg': ['fork ok.', 'badarg pass.'],
    'badsegment': [],
    'cowtest': ['cowtest pass: nested fork, kernel copyout, isolation, readonly protection.'],
    'divzero': ['value is -1.'],
    'exectest': ['exectest: invalid syscall slots and RV64 return checks pass.',
                 'exectest: rejected ELF and pointers preserve the original process.',
                 'exectest: zero-sized segment with file data rejected.',
                 'exectest: user-provided ELF exited with status 42.', 'exectest pass.'],
    # Greetings from concurrent processes can interleave at putc boundaries.
    # Check the post-wait assertions and observed parent/child exit codes;
    # these prove wait semantics without requiring atomic user printf lines.
    'exit': ['I am the parent. Forking the child...', 'exit pass.'],
    'faultread': [], 'faultreadkernel': [],
    'forktest': ['forktest pass.'] + [f'I am child {i}' for i in range(32)],
    'forktree': [],
    'hello': ['Hello world!!.', 'I am process 2.', 'hello pass.'],
    'pgdir': ['I am 2, print pgdir.', 'Sv39 page table: root PA=', 'pgdir pass.'],
    # softint.c explicitly exits; it does not execute a software interrupt.
    'softint': [],
    'spin': ['I am the parent. Forking the child...', 'I am the parent. Running the child...',
             'I am the child. spinning ...', 'I am the parent.  Killing the child...',
             'kill returns 0', 'wait returns 0', 'spin may pass.'],
    'testbss': ['Making sure bss works right...',
                'Yes, good.  Now doing a wild write off the end...', 'testbss may pass.'],
    'waitkill': ['wait child 1.', 'child 1.', 'child 2.', 'kill parent ok.', 'kill child1 ok.'],
    'yield': ['Hello, I am process 2.', 'All done in process 2.', 'yield pass.'] +
             [f'Back in process 2, iteration {i}.' for i in range(5)],
}
KILLED_MAIN = {'badsegment', 'faultread', 'faultreadkernel', 'testbss', 'waitkill'}
EXIT_CODES = {
    'badarg': [0, 0xbeaf], 'cowtest': [0, 23, 17, -9], 'exectest': [0, 0, 42],
    'exit': [0, -0x10384], 'spin': [0, -9], 'waitkill': [-9, -9, 0],
    'forktest': [0] * 33, 'forktree': [0] * 31,
}
EXTRA_MARKERS = [
    '[Extra Allocator] PASS: non-power-of-two size, accounting, slab release',
    '[Extra OOM] PASS: get_pte budgets 0/1 and pgdir_alloc_page budgets 0/1/2 reclaim all pages',
    '[Extra OOM] PASS: failed COW preserves PTE/ref/content; retry isolates writes and reclaims',
    '[Extra OOM] PASS: partial dup_mmap failure reclaims child; exclusive parent COW reuses original pages',
    '[Extra COW] PASS: shared/ref=2 -> copied -> exclusive/ref=1, readonly rejected',
    '[Dirty COW model] vulnerable alias write changed parent readonly page: R -> X',
    '[Dirty COW model] fixed copy_to_user rejected readonly mapping; parent remains R',
    '[Extra COW] PASS: kernel copyout isolation, overflow check, full reclamation',
]


def validate_output(program, output, exit_code=0, timeout=False, extra=False,
                    require_exit_status=True, require_user_output=False):
    """Return named checks; absence of a required observation fails."""
    checks = []
    # do_exit prints atomically with interrupts disabled, but it can start
    # between two putc syscalls from another process. Extract the tagged
    # observation wherever it begins, then rejoin that interrupted user text.
    exit_pattern = r'\[Verify Exit\] pid=(\d+) code=(-?\d+)[ \t]*(?:\r?\n|$)'
    exits = [{'pid': int(pid), 'code': int(code)}
             for pid, code in re.findall(exit_pattern, output)]
    output = re.sub(exit_pattern, '', output)
    line_pattern = r'\[Verify Line\] pid=(\d+) text=([^\r\n]*)(?:\r?\n|$)'
    lines = [{'pid': int(pid), 'text': line}
             for pid, line in re.findall(line_pattern, output)]
    output = re.sub(line_pattern, '', output)
    user_output = ''.join(item['text'] + '\n' for item in lines) if lines else output

    def check(name, passed, expected=None, observed=None):
        item = {'name': name, 'passed': bool(passed)}
        if expected is not None:
            item['expected'] = expected
        if observed is not None:
            item['observed'] = observed
        checks.append(item)

    check('supported_program', program in PROGRAM_MARKERS, sorted(PROGRAM_MARKERS), program)
    check('qemu_exit_code', exit_code == 0, 0, exit_code)
    check('no_timeout', not timeout, False, timeout)
    check('no_kernel_or_user_panic', not re.search(r'(?:kernel|user) panic|BUG:|FAIL:', output))
    if require_user_output:
        check('per_process_user_output_observed', bool(lines))
    for marker in (f'kernel_execve: pid = 2, name = "{program}".',
                   'all user-mode processes have quit.', 'init check memory pass.'):
        check('required_output: ' + marker, marker in output)
    memory = re.findall(r'^init free pages: before=(\d+) after=(\d+)\s*$', output, re.M)
    check('free_page_count_restored', len(memory) == 1 and memory[0][0] == memory[0][1],
          'one equal before/after pair', memory)
    for marker in PROGRAM_MARKERS.get(program, []):
        found = (marker in output if marker.endswith('PA=') else
                 re.search(r'^' + re.escape(marker) + r'\s*$', user_output, re.M) is not None)
        check('program_output: ' + marker, found)
    if program == 'exit':
        check('waitpid_success', re.search(r'^waitpid \d+ ok\.\s*$', user_output, re.M) is not None)
    if program == 'forktree':
        branches = re.findall(r"^[0-9a-f]+: I am '([01]*)'\s*$", user_output, re.M)
        expected = [''.join(bits) for depth in range(5)
                    for bits in itertools.product('01', repeat=depth)]
        check('all_31_forktree_branches_once', Counter(branches) == Counter(expected),
              sorted(expected), sorted(branches))
    faults = [{'pid': int(pid), 'cause': int(cause), 'address': int(addr, 16)}
              for pid, cause, addr in re.findall(
                  r'^user fault: pid=(\d+) cause=(\d+) epc=0x[0-9a-f]+ address=0x([0-9a-f]+)\s*$',
                  output, re.M)]
    expected_fault = {'badsegment': (2, 2, None), 'faultread': (2, 13, 0),
                      'faultreadkernel': (2, 13, 0xfac00000), 'testbss': (2, 15, None)}
    if program in expected_fault:
        pid, cause, addr = expected_fault[program]
        matches = (len(faults) == 1 and faults[0]['pid'] == pid and faults[0]['cause'] == cause
                   and (addr is None or faults[0]['address'] == addr))
        check('expected_user_fault', matches, {'pid': pid, 'cause': cause, 'address': addr}, faults)
    elif program == 'cowtest':
        check('readonly_child_store_fault', len(faults) == 1 and faults[0]['pid'] > 2
              and faults[0]['cause'] == 15, 'one child store page fault (cause=15)', faults)
    else:
        check('no_unexpected_user_fault', not faults, [], faults)
    if require_exit_status:
        expected_main = -9 if program in KILLED_MAIN else 0
        main_exits = [item['code'] for item in exits if item['pid'] == 2]
        check('main_process_exit_status', main_exits == [expected_main], [expected_main], main_exits)
        expected_codes = EXIT_CODES.get(program, [expected_main])
        check('all_process_exit_statuses', Counter(item['code'] for item in exits) == Counter(expected_codes),
              sorted(expected_codes), sorted(item['code'] for item in exits))
        check('each_process_exited_once', len(exits) == len({item['pid'] for item in exits}),
              'unique PID for each exit observation', exits)
    if extra:
        for marker in EXTRA_MARKERS:
            check('extra_test_output: ' + marker, marker in output)
    failures = [item['name'] for item in checks if not item['passed']]
    return {'program': program, 'passed': not failures, 'exit_code': exit_code,
            'timeout': timeout, 'exit_status_observed': require_exit_status,
            'checks': checks, 'failures': failures, 'observed_exits': exits,
            'observed_faults': faults, 'user_output_observed': bool(lines),
            'observed_user_lines': lines}


def source_hashes(root):
    paths = [root / 'Makefile', root / 'CMakeLists.txt']
    for directory in ('kern', 'libs', 'user', 'tools'):
        paths.extend(p for p in (root / directory).rglob('*')
                     if p.is_file() and '__pycache__' not in p.parts)
    return {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(paths) if p.is_file()}


def command_version(command):
    try:
        result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, timeout=15)
        return {'command': command, 'exit_code': result.returncode, 'output': result.stdout.strip()}
    except (OSError, subprocess.TimeoutExpired) as error:
        return {'command': command, 'error': str(error)}


def inject_exit_observer(work):
    proc = work / 'kern/process/proc.c'
    source = proc.read_text(encoding='utf-8')
    target = '    current->exit_code = error_code;'
    if source.count(target) != 1:
        raise RuntimeError('exit observer insertion point is ambiguous or missing')
    proc.write_text(source.replace(target, target +
                    '\n    cprintf("[Verify Exit] pid=%d code=%d\\n", current->pid, error_code);'),
                    encoding='utf-8')
    header = work / 'kern/process/proc.h'
    source = header.read_text(encoding='utf-8')
    target = 'struct proc_struct\n{'
    if source.count(target) != 1:
        raise RuntimeError('per-process output buffer insertion point is ambiguous or missing')
    header.write_text(source.replace(target, target +
        '\n    unsigned verify_line_len;\n    char verify_line[256];'), encoding='utf-8')
    syscall = work / 'kern/syscall/syscall.c'
    source = syscall.read_text(encoding='utf-8')
    target = 'static int sys_putc(uint64_t arg[]) { cputchar((int)arg[0]); return 0; }'
    if source.count(target) != 1:
        raise RuntimeError('putc observer insertion point is ambiguous or missing')
    replacement = r'''static int sys_putc(uint64_t arg[]) {
    int c = (int)arg[0];
    cputchar(c);
    if (c == '\n') {
        current->verify_line[current->verify_line_len] = '\0';
        cprintf("[Verify Line] pid=%d text=%s\n", current->pid, current->verify_line);
        current->verify_line_len = 0;
    } else if (current->verify_line_len < sizeof(current->verify_line) - 1) {
        current->verify_line[current->verify_line_len++] = (char)c;
    } else {
        panic("FAIL: user output observer buffer overflow");
    }
    return 0;
}'''
    syscall.write_text(source.replace(target, replacement), encoding='utf-8')

