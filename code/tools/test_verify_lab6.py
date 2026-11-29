import unittest
import json,tempfile
from pathlib import Path
from unittest.mock import patch
import verify_lab6
from verify_lab6 import validate_new

def sample():
    rows = [f'[Verify Line] pid=2 text=FAIR weight={i} cpu_ms={i*100}' for i in range(1, 6)]
    exits = [f'[Verify Exit] pid={i+2} code={i*100}' for i in range(1, 6)]
    return '\n'.join(['sched class: stride_scheduler',
        'kernel_execve: pid = 2, name = "fairbench".', *rows, *exits,
        '[Verify Line] pid=2 text=fairbench PASS', '[Verify Exit] pid=2 code=0',
        'all user-mode processes have quit.', 'init free pages: before=100 after=100',
        'init check memory pass.'])

class VerifierTests(unittest.TestCase):
    def test_atomic_publication_survives_transient_access_denial(self):
        writer=getattr(verify_lab6,'atomic_json_write',None)
        self.assertIsNotNone(writer)
        with tempfile.TemporaryDirectory() as tmp:
            target=Path(tmp)/'result.json'; target.write_text('{"old":true}',encoding='utf-8')
            actual=verify_lab6.os.replace; calls=[]
            def transient(src,dst):
                calls.append(1)
                if len(calls)<3:raise PermissionError('simulated Windows reader lock')
                return actual(src,dst)
            with patch.object(verify_lab6.os,'replace',side_effect=transient):
                writer(target,{'measured':42})
            self.assertEqual(json.loads(target.read_text(encoding='utf-8')),{'measured':42})
    def test_atomic_publication_preserves_previous_complete_result_on_failure(self):
        writer=getattr(verify_lab6,'atomic_json_write',None)
        self.assertIsNotNone(writer)
        with tempfile.TemporaryDirectory() as tmp:
            target=Path(tmp)/'result.json'; target.write_text('{"old":true}',encoding='utf-8')
            with patch.object(verify_lab6.os,'replace',side_effect=PermissionError('persistent lock')):
                with self.assertRaises(PermissionError):writer(target,{'new':1},attempts=2)
            self.assertEqual(json.loads(target.read_text(encoding='utf-8')),{'old':True})
    def test_sampled_service_overshoot_is_recorded(self):
        rows=[]; exits=[]
        for i,burst in enumerate([300,30,60,20,90]):
            cpu=burst+8 if i==0 else burst
            finish=cpu+1
            rows.append(f'[Verify Line] pid=2 text=BENCH job={i} burst_ms={burst} response_ms=0 turnaround_ms={finish} cpu_ms={cpu}')
            exits.append(f'[Verify Exit] pid={i+3} code={(finish<<10)|(cpu<<20)}')
        text=sample().replace('fairbench','schedbench')
        text='\n'.join(line for line in text.splitlines() if 'FAIR weight' not in line and not re_child_exit(line))
        text+='\n'+'\n'.join(rows+exits)
        self.assertTrue(validate_new('schedbench',text)['passed'])
    def test_cpu_service_cannot_exceed_elapsed_after_first_run(self):
        rows=[]; exits=[]
        for i,burst in enumerate([300,30,60,20,90]):
            finish=burst-10 if i==0 else burst
            rows.append(f'[Verify Line] pid=2 text=BENCH job={i} burst_ms={burst} response_ms=0 turnaround_ms={finish} cpu_ms={burst}')
            exits.append(f'[Verify Exit] pid={i+3} code={(finish<<10)|(burst<<20)}')
        text=sample().replace('fairbench','schedbench')
        text='\n'.join(line for line in text.splitlines() if 'FAIR weight' not in line and not re_child_exit(line))
        text+='\n'+'\n'.join(rows+exits)
        self.assertFalse(validate_new('schedbench',text)['passed'])
    def test_weighted_service_is_accepted(self):
        self.assertTrue(validate_new('fairbench', sample())['passed'])
    def test_missing_worker_is_rejected(self):
        self.assertFalse(validate_new('fairbench', sample().replace('FAIR weight=5 cpu_ms=500','absent'))['passed'])
    def test_panic_is_rejected_even_with_success_marker(self):
        self.assertFalse(validate_new('fairbench', sample()+'\nuser panic at test.c:1') ['passed'])
    def test_wrong_exit_is_rejected(self):
        self.assertFalse(validate_new('fairbench', sample().replace('pid=2 code=0','pid=2 code=1'))['passed'])
    def test_timeout_is_rejected(self):
        self.assertFalse(validate_new('fairbench', sample(),timeout=True)['passed'])
    def test_wrong_policy_is_rejected(self):
        self.assertFalse(validate_new('fairbench', sample(),policy='rr')['passed'])
    def test_leaked_page_is_rejected(self):
        self.assertFalse(validate_new('fairbench', sample().replace('after=100','after=99'))['passed'])
    def test_unfair_service_is_rejected(self):
        text = sample()
        for i in range(2,6): text=text.replace(f'cpu_ms={i*100}', 'cpu_ms=100')
        self.assertFalse(validate_new('fairbench',text)['passed'])

def re_child_exit(line):
    return '[Verify Exit]' in line and 'pid=2 ' not in line

if __name__ == '__main__': unittest.main()
