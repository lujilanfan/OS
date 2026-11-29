#!/usr/bin/env python3
"""Reproduce full acceptance sequentially, keeping timing runs isolated."""
import argparse,json,os,subprocess,sys
from pathlib import Path
from prerequisite_checks import source_hashes,command_version
root=Path(__file__).resolve().parents[1]
evidence=root.parent/'report/evidence';evidence.mkdir(parents=True,exist_ok=True)
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--compiler',choices=['gcc13','gcc15','all'],default='all')
args=parser.parse_args()
compilers=['gcc13','gcc15'] if args.compiler=='all' else [args.compiler]
initial=source_hashes(root);receipts=[]
for compiler in compilers:
    env=os.environ.copy()
    if compiler=='gcc13': env['GCCPREFIX']='/usr/bin/riscv64-unknown-elf-'
    else:
        env['GCCPREFIX']='/home/lxj/compiler-course/riscv-elf-toolchains/bin/riscv64-unknown-elf-'
        env['LD_LIBRARY_PATH']='/home/lxj/compiler-course/riscv-elf-toolchains/lib:'+env.get('LD_LIBRARY_PATH','')
    commands=[('grade',['make','grade',f'GRADE_EVIDENCE=../report/evidence/final-grade-{compiler}']),
              ('users',[sys.executable,'tools/verify_lab6.py','--extra','--prefix',f'final-users-{compiler}']),
              ('matrix',[sys.executable,'tools/verify_lab6.py','--matrix','--repeat','3',
                         '--prefix',f'final-matrix-{compiler}'])]
    for stage,command in commands:
        print(f'Running {compiler} {stage}',flush=True)
        with (evidence/f'final-{stage}-{compiler}-console.log').open('w',encoding='utf-8') as log:
            child=subprocess.Popen(command,cwd=root,env=env,stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT,text=True,bufsize=1)
            for line in child.stdout:log.write(line);log.flush();print(line,end='',flush=True)
            code=child.wait()
        receipts.append({'compiler':compiler,'stage':stage,'command':command,'exit_code':code})
        if code:
            (evidence/'acceptance-receipt.json').write_text(json.dumps(receipts,indent=2)+'\n',encoding='utf-8')
            raise SystemExit(code)
receipt={'stages':receipts,'source_sha256':initial,
         'source_unchanged_during_run':initial==source_hashes(root)}
(evidence/'acceptance-receipt.json').write_text(json.dumps(receipt,indent=2)+'\n',encoding='utf-8')
if not receipt['source_unchanged_during_run']:raise SystemExit('source changed during acceptance')
print('Both compiler acceptance suites completed.',flush=True)
