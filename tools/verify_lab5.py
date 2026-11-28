#!/usr/bin/env python3
"""Run user programs in a temporary tree, retaining explicit behavioral evidence.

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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--programs', nargs='*')
    parser.add_argument('--extra', action='store_true')
    parser.add_argument('--prefix', default='verify')
    args = parser.parse_args()
    if not re.fullmatch(r'[A-Za-z0-9_-]+', args.prefix):
        parser.error('--prefix must contain only letters, numbers, underscores or hyphens')
    programs = args.programs or sorted(p.stem for p in (ROOT / 'user').glob('*.c'))
    unknown = sorted(set(programs) - PROGRAM_MARKERS.keys())
    if unknown:
        parser.error('no behavioral specification for program(s): ' + ', '.join(unknown))
    evidence = ROOT / 'report/evidence'
    evidence.mkdir(parents=True, exist_ok=True)
    results = []
    compiler = os.environ.get('GCCPREFIX', 'riscv64-unknown-elf-') + 'gcc'
    qemu = shlex.split(os.environ.get('QEMU', 'qemu-system-riscv64'))
    manifest = {
        'started_at_utc': datetime.now(timezone.utc).isoformat(),
        'programs': programs, 'extra': args.extra, 'source_sha256': source_hashes(ROOT),
        'platform': platform.platform(), 'python': platform.python_version(),
        'environment': {key: os.environ[key] for key in ('GCCPREFIX', 'QEMU', 'MAKEFLAGS')
                        if key in os.environ},
        'toolchain': {'compiler': command_version([compiler, '--version']),
                      'qemu': command_version(qemu + ['--version']),
                      'make': command_version(['make', '--version'])},
        'temporary_instrumentation': ['one observational do_exit PID/status print',
                                     '256-byte per-PCB putc line buffer and atomic tagged line print'] +
                                     (['test_cow.c invoked before proc_init'] if args.extra else []),
        'images': {},
    }
    manifest_path = evidence / f'{args.prefix}-manifest.json'

    def save_manifest():
        manifest_path.write_text(json.dumps(manifest, indent=2), encoding='utf-8')

    save_manifest()
    with tempfile.TemporaryDirectory(prefix='lab5-verify-') as temporary:
        work = Path(temporary)
        shutil.copytree(ROOT, work, dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns('.git', 'obj', 'bin', 'report', '实验要求', '__pycache__'))
        inject_exit_observer(work)
        if args.extra:
            shutil.copyfile(work / 'tools/test_cow.c', work / 'kern/mm/test_cow.c')
            init = work / 'kern/init/init.c'
            source = init.read_text(encoding='utf-8')
            target = '    proc_init();'
            if source.count(target) != 1:
                raise RuntimeError('extra test insertion point is ambiguous or missing')
            init.write_text(source.replace(target, '    extern void test_lab5_extra(void);\n'
                         '    test_lab5_extra();\n' + target), encoding='utf-8')
        manifest['temporary_source_sha256'] = source_hashes(work)
        save_manifest()
        buildlog = evidence / f'{args.prefix}-build.log'
        with buildlog.open('w', encoding='utf-8') as log:
            build = subprocess.run(['make', '-j4'], cwd=work, stdout=log, stderr=subprocess.STDOUT)
        if build.returncode:
            print(buildlog.read_text(encoding='utf-8')[-7000:])
            return build.returncode
        for program in programs:
            with buildlog.open('a', encoding='utf-8') as log:
                build = subprocess.run(['make', '-j4', f'build-{program}'], cwd=work,
                                       stdout=log, stderr=subprocess.STDOUT)
            if build.returncode:
                print(buildlog.read_text(encoding='utf-8')[-5000:])
                return build.returncode
            manifest['images'][program] = {
                name: hashlib.sha256((work / name).read_bytes()).hexdigest()
                for name in ('bin/ucore.img', 'bin/kernel', f'obj/__user_{program}.out')}
            command = qemu + ['-machine', 'virt', '-nographic', '-bios', 'default',
                              '-kernel', 'bin/ucore.img', '-no-reboot']
            timeout = False
            try:
                run = subprocess.run(command, cwd=work, stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT, timeout=25)
                output, code = run.stdout.decode(errors='replace'), run.returncode
            except subprocess.TimeoutExpired as error:
                output, code, timeout = (error.stdout or b'').decode(errors='replace'), -1, True
            (evidence / f'{args.prefix}-{program}.log').write_text(output, encoding='utf-8')
            # Exception-only programs need not print a completed user line.
            result = validate_output(program, output, code, timeout, args.extra,
                                     require_user_output=bool(PROGRAM_MARKERS[program]))
            result['source_manifest'] = manifest_path.name
            results.append(result)
            print(f'{program}: {"PASS" if result["passed"] else "FAIL"}', flush=True)
            if not result['passed']:
                print('Failed checks: ' + '; '.join(result['failures']), flush=True)
                print(output[-6000:], flush=True)
            save_manifest()
        manifest['completed_at_utc'] = datetime.now(timezone.utc).isoformat()
        manifest['source_unchanged_during_run'] = manifest['source_sha256'] == source_hashes(ROOT)
        save_manifest()
        (evidence / f'{args.prefix}-summary.json').write_text(json.dumps(results, indent=2), encoding='utf-8')
    return 0 if all(item['passed'] for item in results) and manifest['source_unchanged_during_run'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
