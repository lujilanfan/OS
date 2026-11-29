#!/usr/bin/env python3
"""Run real RISC-V programs against selectable schedulers in a temporary copy."""
import argparse
from collections import Counter
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import tempfile
import time
from prerequisite_checks import (PROGRAM_MARKERS, validate_output, inject_exit_observer,
                                 source_hashes, command_version, EXTRA_MARKERS)

ROOT = Path(__file__).resolve().parents[1]
POLICIES = ['rr', 'stride', 'fifo', 'sjf', 'srtf', 'priority', 'mlfq', 'cfs']
CLASS_NAMES = dict(zip(POLICIES, ['RR_scheduler', 'stride_scheduler', 'FIFO_scheduler',
    'SJF_scheduler', 'SRTF_scheduler', 'priority_scheduler', 'MLFQ_scheduler', 'CFS_scheduler']))
NEW_MARKERS = {
    'schedcheck': ['schedcheck: time/priority/burst/cpu/yield PASS'],
    'sleeptest': ['sleeptest: wake/kill/cancel/reap PASS'],
    'schedbench': ['schedbench PASS'], 'fairbench': ['fairbench PASS'],
    'yieldbench': ['yieldbench PASS'],
    'matrix': ['fork ok.', 'matrix pass.'],
    'priority': ['main: fork ok,now need to wait pids.', 'main: wait pids over'],
}

def atomic_json_write(path, value, attempts=12):
    """Publish whole records; tolerate brief Windows/WSL reader-lock conflicts."""
    path=Path(path)
    temporary=path.with_name(path.name+f'.{os.getpid()}.tmp')
    temporary.write_text(json.dumps(value,indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
    try:
        for attempt in range(attempts):
            try:
                os.replace(temporary,path)
                return
            except PermissionError:
                if attempt+1==attempts:raise
                time.sleep(.05*(attempt+1))
    finally:
        if temporary.exists():temporary.unlink()

def validate_new(program, output, code=0, timeout=False, policy='stride'):
    failures, metrics = [], {}
    def check(name, condition):
        if not condition: failures.append(name)
    lines = [(int(pid), text) for pid, text in re.findall(
        r'\[Verify Line\] pid=(\d+) text=([^\r\n]*)', output)]
    text = '\n'.join(row for _, row in lines)
    parent = '\n'.join(row for pid, row in lines if pid == 2)
    exits = [(int(pid), int(status)) for pid, status in re.findall(
        r'\[Verify Exit\] pid=(\d+) code=(-?\d+)', output)]
    check('qemu_exit', code == 0 and not timeout)
    check('no_panic', not re.search(r'(kernel|user) panic|BUG:|FAIL:', output))
    check('no_user_fault', 'user fault:' not in output)
    check('policy_selected', f'sched class: {CLASS_NAMES[policy]}' in output)
    for marker in [f'kernel_execve: pid = 2, name = "{program}".',
                   'all user-mode processes have quit.', 'init check memory pass.']:
        check('required: ' + marker, marker in output)
    pages = re.findall(r'^init free pages: before=(\d+) after=(\d+)\s*$', output, re.M)
    check('pages_restored', len(pages) == 1 and pages[0][0] == pages[0][1])
    check('main_exit_zero', [value for pid, value in exits if pid == 2] == [0])
    check('unique_exits', len(exits) == len({pid for pid, _ in exits}))
    for marker in NEW_MARKERS.get(program, []): check('user: ' + marker, marker in text.splitlines())
    children = [(pid, value) for pid, value in exits if pid != 2]
    expected_n = {'schedcheck': 0, 'sleeptest': 1, 'matrix': 21, 'yieldbench': 2}.get(program, 5)
    check('child_count', len(children) == expected_n)
    if program == 'sleeptest': check('killed_sleeper', [x[1] for x in children] == [-9])
    elif program == 'matrix':
        done = [int(pid) for pid in re.findall(r'^pid (\d+) done!\.$', text, re.M)]
        running = [int(pid) for pid in re.findall(r'^pid (\d+) is running \(\d+ times\)!\.$', text, re.M)]
        check('all_matrix_workers', Counter(done) == Counter(pid for pid, _ in children) == Counter(running))
        check('matrix_exit_codes', all(value == 0 for _, value in children))
    elif program == 'yieldbench':
        rows = [(int(i), int(cpu)) for i,cpu in re.findall(r'^YIELD worker=(\d+) cpu_ms=(\d+)$',parent,re.M)]
        check('two_yield_workers',len(rows)==2 and {i for i,_ in rows}=={0,1})
        for i,cpu in rows: check('yield_exit_matches',(i+3,cpu) in children and cpu>0)
        if len(rows)==2 and sum(v for _,v in rows)>0:
            rows.sort(); share=rows[0][1]/sum(v for _,v in rows)
            check('yield_service_distribution',abs(share-.5)<.08 if policy=='cfs' else share<.25)
            metrics={'service_ms':[v for _,v in rows],'yielding_share':share}
    elif program == 'schedbench':
        rows = [dict(zip(['job', 'burst_ms', 'response_ms', 'turnaround_ms', 'cpu_ms'], map(int, row)))
                for row in re.findall(r'^BENCH job=(\d+) burst_ms=(\d+) response_ms=(\d+) '
                                      r'turnaround_ms=(\d+) cpu_ms=(\d+)$', parent, re.M)]
        check('five_benchmark_rows', len(rows) == 5 and {r['job'] for r in rows} == set(range(5)))
        bursts = [300, 30, 60, 20, 90]
        for r in rows:
            if r['job'] >= 5: continue
            check('service_budget', r['burst_ms'] == bursts[r['job']] and
                  r['burst_ms'] <= r['cpu_ms'] < 1024)
            check('time_order', r['turnaround_ms'] >= r['response_ms'] and
                  r['turnaround_ms'] - r['response_ms'] + 2 >= r['cpu_ms'])
            packed = r['response_ms'] | (r['turnaround_ms'] << 10) | (r['cpu_ms'] << 20)
            check('packed_exit_matches', (r['job'] + 3, packed) in children)
        if rows:
            metrics = {'jobs': rows, 'mean_response_ms': sum(r['response_ms'] for r in rows)/len(rows),
                       'mean_turnaround_ms': sum(r['turnaround_ms'] for r in rows)/len(rows),
                       'mean_waiting_ms': sum(r['turnaround_ms']-r['cpu_ms'] for r in rows)/len(rows)}
    elif program in ('fairbench', 'priority'):
        if program == 'fairbench':
            rows = [(int(w), int(cpu)) for w, cpu in re.findall(r'^FAIR weight=(\d+) cpu_ms=(\d+)$', parent, re.M)]
            check('five_fair_rows', len(rows) == 5 and {w for w, _ in rows} == set(range(1,6)))
            for w, cpu in rows: check('service_exit_matches', (w + 2, cpu) in children and cpu > 0)
        else:
            rows = [(int(pid)-2, int(acc)) for pid, acc in re.findall(
                r'^main: pid (\d+), acc (\d+), time \d+$', parent, re.M)]
            check('five_priority_rows', len(rows) == 5 and {w for w, _ in rows} == set(range(1,6)))
            for w, acc in rows: check('priority_exit_matches', (w + 2, acc) in children and acc > 0)
        if len(rows) == 5 and sum(v for _, v in rows) > 0:
            rows.sort(); total = sum(v for _, v in rows)
            expected = [1/5]*5 if policy == 'rr' else [i/15 for i in range(1,6)]
            observed = [v/total for _, v in rows]
            error = max(abs(a-b) for a,b in zip(expected, observed))
            check('weighted_share', error <= .075)
            metrics = {'weights': [w for w,_ in rows], 'values': [v for _,v in rows],
                       'unit': 'cpu_ms' if program == 'fairbench' else 'iterations',
                       'observed_shares': observed, 'ideal_shares': expected, 'max_share_error': error}
    return {'program': program, 'policy': policy, 'passed': not failures, 'failures': failures,
            'exit_code': code, 'timeout': timeout, 'observed_exits': exits, 'metrics': metrics}

def inject_pcb_check(work):
    path = work/'kern/process/proc.c'
    source = path.read_text(encoding='utf-8')
    anchor = '    idleproc = alloc_proc();'
    assert source.count(anchor) == 1
    check = '''    struct proc_struct *probe = alloc_proc();
    assert(probe && probe->state == PROC_UNINIT && probe->rq == NULL);
    assert(list_empty(&probe->run_link) && list_empty(&probe->timer_link));
    assert(!probe->lab6_run_pool.parent && !probe->lab6_run_pool.left && !probe->lab6_run_pool.right);
    assert(probe->time_slice == 0 && probe->lab6_stride == 0 && probe->lab6_priority == 1);
    assert(probe->sched_runtime == 0 && probe->sched_waking);
    kfree(probe);
    cprintf("[Verify PCB] scheduler fields initialized\\n");
'''
    path.write_text(source.replace(anchor, check+anchor),encoding='utf-8')

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--programs', nargs='+')
    parser.add_argument('--policies', nargs='+', choices=POLICIES, default=['stride'])
    parser.add_argument('--matrix', action='store_true')
    parser.add_argument('--repeat', type=int, default=1)
    parser.add_argument('--prefix', default='verify')
    parser.add_argument('--extra', action='store_true')
    args = parser.parse_args()
    if not re.fullmatch(r'[A-Za-z0-9_-]+',args.prefix) or not 1 <= args.repeat <= 10:
        parser.error('invalid prefix or repeat (1..10)')
    if args.matrix:
        policies = POLICIES if args.policies == ['stride'] else args.policies
        jobs = [(p,n) for p in policies for n in ['hello','schedcheck','sleeptest','schedbench']]
        jobs += [(p,n) for p in policies if p in ['rr','stride','cfs']
                 for n in ['fairbench','priority','yieldbench','cowtest','forktree']]
    else:
        programs = args.programs or sorted(p.stem for p in (ROOT/'user').glob('*.c'))
        jobs = [(p,n) for p in args.policies for n in programs]
    if any(n not in PROGRAM_MARKERS and n not in NEW_MARKERS for _,n in jobs):
        parser.error('program has no behavioral specification')
    evidence = ROOT.parent/'report/evidence'; evidence.mkdir(parents=True,exist_ok=True)
    compiler = os.environ.get('GCCPREFIX','riscv64-unknown-elf-')+'gcc'
    qemu = shlex.split(os.environ.get('QEMU','qemu-system-riscv64'))
    manifest = {'started_at_utc':datetime.now(timezone.utc).isoformat(),
        'source_sha256':source_hashes(ROOT), 'jobs':jobs, 'repeat':args.repeat,
        'tools':{'compiler':command_version([compiler,'--version']),
                 'qemu':command_version(qemu+['--version']), 'make':command_version(['make','--version'])},
        'temporary_instrumentation':['per-PID exit/line observations','PCB initialization assertions']+
                                    (['Lab5 allocator/COW/fault-injection checks'] if args.extra else []),
        'images':{}}
    manifest_path = evidence/f'{args.prefix}-manifest.json'
    summary_path = evidence/f'{args.prefix}-summary.json'
    results=[]
    def save():
        atomic_json_write(manifest_path,manifest)
        atomic_json_write(summary_path,results)
    save()
    with tempfile.TemporaryDirectory(prefix='lab6-verify-') as tmp:
        work=Path(tmp)
        shutil.copytree(ROOT,work,dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns('obj','bin','.git','__pycache__','.qemu.out','.gdb.in'))
        inject_exit_observer(work); inject_pcb_check(work)
        if args.extra:
            shutil.copyfile(work/'tools/test_cow.c',work/'kern/mm/test_cow.c')
            path=work/'kern/init/init.c'; source=path.read_text(encoding='utf-8')
            source=source.replace('    proc_init();','    extern void test_lab5_extra(void);\n'
                '    test_lab5_extra();\n    proc_init();')
            path.write_text(source,encoding='utf-8')
        manifest['temporary_source_sha256']=source_hashes(work); save()
        for policy,program in jobs:
            repeat = args.repeat if program in ['schedbench','fairbench','priority','yieldbench'] else 1
            for iteration in range(repeat):
                tag=f'{policy}-{program}-r{iteration+1}'
                command=['make','-j4',f'SCHED={policy}',f'build-{program}']
                with (evidence/f'{args.prefix}-build.log').open('a',encoding='utf-8') as log:
                    log.write('\nCOMMAND: '+shlex.join(command)+'\n');log.flush()
                    build=subprocess.run(command,cwd=work,stdout=log,stderr=subprocess.STDOUT)
                if build.returncode:
                    print((evidence/f'{args.prefix}-build.log').read_text(encoding='utf-8')[-5000:])
                    return build.returncode
                manifest['images'][tag]={n:hashlib.sha256((work/n).read_bytes()).hexdigest()
                    for n in ['bin/ucore.img','bin/kernel',f'obj/__user_{program}.out']}
                command=qemu+['-machine','virt','-nographic','-bios','default','-kernel','bin/ucore.img','-no-reboot']
                timeout=False
                try:
                    run=subprocess.run(command,cwd=work,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,
                                       timeout=60 if program=='matrix' else 20)
                    output,code=run.stdout.decode(errors='replace'),run.returncode
                except subprocess.TimeoutExpired as ex:
                    output,code,timeout=(ex.stdout or b'').decode(errors='replace'),-1,True
                (evidence/f'{args.prefix}-{tag}.log').write_text(output,encoding='utf-8')
                if program in PROGRAM_MARKERS:
                    result=validate_output(program,output,code,timeout,args.extra,
                                           require_user_output=bool(PROGRAM_MARKERS[program]))
                    result['policy']=policy
                    if f'sched class: {CLASS_NAMES[policy]}' not in output:
                        result['passed']=False;result['failures'].append('policy_selected')
                else:
                    result=validate_new(program,output,code,timeout,policy)
                    if args.extra:
                        for marker in EXTRA_MARKERS:
                            if marker not in output:
                                result['passed']=False;result['failures'].append(marker)
                if '[Verify PCB] scheduler fields initialized' not in output:
                    result['passed']=False;result['failures'].append('PCB initialization check missing')
                result.update({'iteration':iteration+1,'log':f'{args.prefix}-{tag}.log'})
                results.append(result)
                print(tag+': '+('PASS' if result['passed'] else 'FAIL'),flush=True)
                if not result['passed']: print('; '.join(result['failures'])+'\n'+output[-4500:],flush=True)
                save()
        manifest['completed_at_utc']=datetime.now(timezone.utc).isoformat()
        manifest['source_unchanged_during_run']=manifest['source_sha256']==source_hashes(ROOT);save()
    print(f'{sum(r["passed"] for r in results)}/{len(results)} runs passed',flush=True)
    return 0 if all(r['passed'] for r in results) and manifest['source_unchanged_during_run'] else 1

if __name__=='__main__': raise SystemExit(main())
