#!/usr/bin/env python3
"""Build the discrete driver against the actual C scheduler modules."""
from pathlib import Path
import subprocess,tempfile,json,hashlib
from prerequisite_checks import source_hashes,command_version
root=Path(__file__).resolve().parents[1]
evidence=root.parent/'report/evidence';evidence.mkdir(parents=True,exist_ok=True)
before=source_hashes(root)
with tempfile.TemporaryDirectory(prefix='lab6-model-') as tmp:
    executable=Path(tmp)/'models'
    includes=['libs','kern/debug','kern/process','kern/trap','kern/mm','kern/schedule','kern/driver']
    sources=['tools/host_support.c','tools/bench_schedulers.c','kern/schedule/default_sched.c',
             'kern/schedule/default_sched_stride.c','kern/schedule/sched_basic.c',
             'kern/schedule/sched_cfs.c','libs/rbtree.c']
    command=['gcc','-D__riscv_xlen=64','-std=gnu99','-fno-builtin','-O2','-g']
    command += ['-I'+d for d in includes]+sources+['-o',str(executable)]
    subprocess.run(command,cwd=root,check=True)
    result=subprocess.run([str(executable)],capture_output=True,check=True)
    (evidence/'model-results.csv').write_bytes(result.stdout)
    manifest={'compiler':command_version(['gcc','--version']),'source_sha256':before,
              'source_unchanged_during_run':before==source_hashes(root),
              'executable_sha256':hashlib.sha256(executable.read_bytes()).hexdigest(),
              'clock_tick_ms':10,'steady_horizon_ticks':3000,
              'description':'Direct execution of production policies with a discrete single-CPU driver; not QEMU wall time.'}
    (evidence/'model-manifest.json').write_text(json.dumps(manifest,indent=2)+'\n',encoding='utf-8')
print(result.stdout.decode(),end='')
