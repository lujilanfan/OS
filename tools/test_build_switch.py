#!/usr/bin/env python3
"""Ensure build-PROGRAM changes the image even after output timestamp drift."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prefix', default='build-switch')
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    evidence = root / 'report/evidence'
    evidence.mkdir(parents=True, exist_ok=True)
    metadata = {'future_seconds': 120, 'first': 'hello', 'second': 'forktest'}
    with tempfile.TemporaryDirectory(prefix='lab5-build-switch-') as temporary:
        work = Path(temporary)
        shutil.copytree(root, work, dirs_exist_ok=True, ignore=shutil.ignore_patterns(
            '.git', 'obj', 'bin', 'report', 'docs', '实验要求', '__pycache__'))
        buildlog = evidence / f'{args.prefix}-build.log'
        with buildlog.open('w') as log:
            subprocess.run(['make', '-j4', 'build-hello'], cwd=work,
                           stdout=log, stderr=subprocess.STDOUT, check=True)
            image = work / 'bin/ucore.img'
            metadata['hello_image_sha256'] = digest(image)
            # A newer output must not hide the changed TEST/TESTSTART defines.
            future = time.time() + metadata['future_seconds']
            for relative in ('bin/kernel', 'bin/ucore.img'):
                os.utime(work / relative, (future, future))
            subprocess.run(['make', '-j4', 'build-forktest'], cwd=work,
                           stdout=log, stderr=subprocess.STDOUT, check=True)
            metadata['second_image_sha256'] = digest(image)
        command = ['qemu-system-riscv64', '-machine', 'virt', '-nographic',
                   '-bios', 'default', '-kernel', 'bin/ucore.img', '-no-reboot']
        run = subprocess.run(command, cwd=work, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, timeout=25)
        output = run.stdout.decode(errors='replace')
        (evidence / f'{args.prefix}-serial.log').write_text(output)
        metadata['qemu_exit_code'] = run.returncode
        metadata['passed'] = (run.returncode == 0 and
            'kernel_execve: pid = 2, name = "forktest".' in output and
            'forktest pass.' in output and 'init check memory pass.' in output and
            'kernel panic' not in output and 'user panic' not in output and
            metadata['hello_image_sha256'] != metadata['second_image_sha256'])
    (evidence / f'{args.prefix}-metadata.json').write_text(json.dumps(metadata, indent=2))
    print(json.dumps(metadata, indent=2))
    return 0 if metadata['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
