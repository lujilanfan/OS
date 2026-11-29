#!/usr/bin/env python3
"""Capture real Xterm sessions on a private Xvfb desktop; never draw log text."""
from pathlib import Path
import hashlib,json,os,re,shlex,shutil,subprocess,sys,tempfile,time
root=Path(__file__).resolve().parents[2]
code=root/'code';evidence=root/'report/evidence';images=root/'report/images'
images.mkdir(parents=True,exist_ok=True)
sys.path.insert(0,str(code/'tools'))
from prerequisite_checks import source_hashes
source=source_hashes(code)
helper='/mnt/c/Users/lxj/.codex/skills/screenshot/scripts/take_screenshot.py'
records=[]
with tempfile.TemporaryDirectory(prefix='lab6-capture-') as tmp:
    work=Path(tmp)/'code'
    shutil.copytree(code,work,ignore=shutil.ignore_patterns('obj','bin','__pycache__','.qemu.out','.gdb.in'))
    display=':94';base=os.environ.copy();base['DISPLAY']=display
    with (evidence/'capture-xserver.log').open('w') as serverlog:
        server=subprocess.Popen(['Xvfb',display,'-screen','0','1600x1100x24','-nolisten','tcp'],
                                stdout=serverlog,stderr=subprocess.STDOUT)
        try:
            for _ in range(100):
                p=subprocess.run(['xdpyinfo'],env=base,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
                if p.returncode==0:break
                time.sleep(.1)
            else:raise RuntimeError('Xvfb did not become ready')
            cases=[('grade-gcc13','gcc13',None,None),('grade-gcc15','gcc15',None,None),
                   ('qemu-stride','gcc13','stride','priority'),('qemu-cfs-yield','gcc13','cfs','yieldbench')]
            for name,compiler,policy,program in cases:
                env=base.copy()
                env['GCCPREFIX']=('/usr/bin/riscv64-unknown-elf-' if compiler=='gcc13' else
                    '/home/lxj/compiler-course/riscv-elf-toolchains/bin/riscv64-unknown-elf-')
                if compiler=='gcc15':env['LD_LIBRARY_PATH']='/home/lxj/compiler-course/riscv-elf-toolchains/lib:'+env.get('LD_LIBRARY_PATH','')
                if program:
                    build=['make','-j4',f'SCHED={policy}',f'build-{program}']
                    with (evidence/f'capture-{name}-build.log').open('w') as log:
                        subprocess.run(build,cwd=work,env=env,stdout=log,stderr=subprocess.STDOUT,check=True)
                    command=['make',f'SCHED={policy}','qemu']
                else:
                    env['GRADE_EVIDENCE']=str(evidence/f'capture-{name}')
                    command=['make','grade']
                ready=Path(tmp)/(name+'.ready');raw=Path(tmp)/(name+'.console.log')
                script=Path(tmp)/(name+'.sh')
                script.write_text('#!/bin/bash\nset -o pipefail\ncd '+shlex.quote(str(work))+'\n'
                    'set -x\n'+(shlex.join([env['GCCPREFIX']+'gcc','--version'])+' | head -1\n' if not program else '')+
                    shlex.join(command)+' 2>&1 | tee '+shlex.quote(str(raw))+'\n'
                    'status=${PIPESTATUS[0]}\nset +x\nprintf "\\nprocess exit: %s\\n" "$status"\n'
                    'printf "%s" "$status" > '+shlex.quote(str(ready))+'\n'
                    'while true; do sleep 1; done\n',encoding='utf-8')
                title='Lab6 '+name
                with (evidence/f'capture-{name}-xterm.log').open('w') as termlog:
                    terminal=subprocess.Popen(['xterm','-u8','-fa','DejaVu Sans Mono','-fs','13',
                        '-bg','#121212','-fg','#eeeeee','-geometry',('110x24+0+0' if not program else '118x44+0+0'),
                        '-title',title,'-e','bash',str(script)],env=env,stdout=termlog,stderr=subprocess.STDOUT)
                    try:
                        deadline=time.monotonic()+55
                        while not ready.exists():
                            if terminal.poll() is not None:raise RuntimeError('Xterm exited early')
                            if time.monotonic()>deadline:raise TimeoutError(name)
                            time.sleep(.1)
                        status=int(ready.read_text());text=raw.read_text(encoding='utf-8',errors='replace')
                        raw_saved=evidence/f'capture-{name}.log'
                        shutil.copyfile(raw,raw_saved)
                        assert status==0 and 'kernel panic' not in text and 'user panic' not in text
                        assert ('Total Score: 60/60' in text) if not program else ('init check memory pass.' in text)
                        tree=subprocess.check_output(['xwininfo','-root','-tree'],env=env,text=True)
                        matches=[line for line in tree.splitlines() if '"'+title+'"' in line]
                        assert len(matches)==1,matches
                        window=int(re.search(r'0x[0-9a-f]+',matches[0]).group(),16)
                        time.sleep(.2)
                        output=images/(name+'.png')
                        capture=[sys.executable,helper,'--window-id',str(window),'--path',str(output)]
                        subprocess.run(capture,env=env,check=True)
                        records.append({'name':name,'compiler':compiler,'command':command,
                            'exit_code':status,'window_id':window,'capture_tool':capture,
                            'raw_output':raw_saved.name,'png_sha256':hashlib.sha256(output.read_bytes()).hexdigest()})
                        print(name+' captured',flush=True)
                    finally:
                        terminal.terminate()
                        try:terminal.wait(timeout=3)
                        except subprocess.TimeoutExpired:terminal.kill();terminal.wait()
        finally:
            server.terminate();server.wait(timeout=5)
metadata={'method':'Real Xterm shell/QEMU/GNU Make on a private Xvfb display; native screenshot helper.',
          'records':records,'source_sha256':source,'source_unchanged_during_capture':source==source_hashes(code)}
(evidence/'capture-metadata.json').write_text(json.dumps(metadata,indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
