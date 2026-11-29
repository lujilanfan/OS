#!/usr/bin/env python3
"""Check selected program/policy after making old outputs newer than the clock."""
from pathlib import Path
import hashlib,json,os,shutil,subprocess,tempfile,time
root=Path(__file__).resolve().parents[1]
evidence=root.parent/'report/evidence';evidence.mkdir(parents=True,exist_ok=True)
results=[]
with tempfile.TemporaryDirectory(prefix='lab6-switch-') as tmp:
    work=Path(tmp);shutil.copytree(root,work,dirs_exist_ok=True,
        ignore=shutil.ignore_patterns('obj','bin','__pycache__','.qemu.out','.gdb.in'))
    for policy,program in [('rr','hello'),('rr','forktest'),('cfs','hello')]:
        for name in ['bin/kernel','bin/ucore.img']:
            p=work/name
            if p.exists(): os.utime(p,(time.time()+120,time.time()+120))
        command=['make','-j4',f'SCHED={policy}',f'build-{program}']
        b=subprocess.run(command,cwd=work,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        (evidence/f'switch-{policy}-{program}-build.log').write_bytes(b.stdout)
        if b.returncode: raise RuntimeError(b.stdout.decode(errors='replace'))
        r=subprocess.run(['make',f'SCHED={policy}','qemu'],cwd=work,
                         stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=30)
        out=r.stdout.decode(errors='replace')
        (evidence/f'switch-{policy}-{program}-serial.log').write_bytes(r.stdout)
        required=[f'name = "{program}".',('RR_scheduler' if policy=='rr' else 'CFS_scheduler'),
                  f'{program} pass.','all user-mode processes have quit.','init check memory pass.']
        passed=r.returncode==0 and all(s in out for s in required) and 'panic' not in out
        results.append({'policy':policy,'program':program,'passed':passed,'future_offset_seconds':120,
                        'image_sha256':hashlib.sha256((work/'bin/ucore.img').read_bytes()).hexdigest()})
        print(policy,program,'PASS' if passed else 'FAIL',flush=True)
(evidence/'build-switch-summary.json').write_text(json.dumps(results,indent=2)+'\n',encoding='utf-8')
raise SystemExit(0 if all(r['passed'] for r in results) else 1)
