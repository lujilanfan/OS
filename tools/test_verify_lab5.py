"""Regression cases for a QEMU run ending cleanly before the test succeeds."""
from pathlib import Path
import itertools
import unittest
from verify_lab5 import validate_output


def clean_shutdown(program):
    return (f'kernel_execve: pid = 2, name = "{program}".\n'
            'all user-mode processes have quit.\n'
            'init free pages: before=31560 after=31560\n'
            'init check memory pass.\n')


class OutputValidationTests(unittest.TestCase):
    def forktree_with_captured_lines(self, omit=None):
        branches = [''.join(bits) for depth in range(5)
                    for bits in itertools.product('01', repeat=depth)]
        output = clean_shutdown('forktree') + "0009: I 001e: I am '0111'\nam '010'\n"
        for pid, branch in enumerate(branches, start=2):
            if branch != omit:
                output += f"[Verify Line] pid={pid} text={pid:04x}: I am '{branch}'\n"
            output += f'[Verify Exit] pid={pid} code=0\n'
        return output

    def test_captured_lines_preserve_forktree_branch_checks(self):
        result = validate_output('forktree', self.forktree_with_captured_lines())
        self.assertTrue(result['passed'], result['failures'])
        self.assertTrue(result.get('user_output_observed'))

    def test_missing_captured_forktree_branch_is_rejected(self):
        result = validate_output('forktree', self.forktree_with_captured_lines(omit='0111'))
        self.assertIn('all_31_forktree_branches_once', result['failures'])

    def test_cowtest_must_reach_success_assertions(self):
        result = validate_output('cowtest', clean_shutdown('cowtest'), require_exit_status=False)
        self.assertFalse(result['passed'])
        self.assertTrue(any('cowtest pass:' in name for name in result['failures']))

    def test_exectest_must_reach_success_assertions(self):
        result = validate_output('exectest', clean_shutdown('exectest'), require_exit_status=False)
        self.assertFalse(result['passed'])
        self.assertTrue(any('exectest pass.' in name for name in result['failures']))

    def test_exit_zero_of_qemu_does_not_prove_user_exit_zero(self):
        output = clean_shutdown('hello') + 'Hello world!!.\nI am process 2.\nhello pass.\n'
        output += '[Verify Exit] pid=2 code=-9\n'
        result = validate_output('hello', output)
        self.assertIn('main_process_exit_status', result['failures'])

    def test_fault_at_wrong_address_is_rejected(self):
        output = clean_shutdown('faultread')
        output += 'user fault: pid=2 cause=13 epc=0x800000 address=0x10\n'
        output += '[Verify Exit] pid=2 code=-9\n'
        self.assertIn('expected_user_fault', validate_output('faultread', output)['failures'])

    def test_missing_exit_observation_is_rejected(self):
        self.assertIn('main_process_exit_status',
                      validate_output('softint', clean_shutdown('softint'))['failures'])

    def test_exit_allows_interleaved_parent_child_greetings(self):
        # This interleaving occurred in a real preemptive QEMU run. The
        # waitpid success line follows its exit-code and double-wait asserts.
        output = clean_shutdown('exit') + (
            'I am the parent. Forking the child...\n'
            'I am parent, fork a child pid 3\n'
            'I am the parent, waI am the child.\n'
            'iting now..\n'
            '[Verify Exit] pid=3 code=-66436\n'
            'waitpid 3 ok.\nexit pass.\n'
            '[Verify Exit] pid=2 code=0\n')
        self.assertTrue(validate_output('exit', output)['passed'])

    def test_exit_still_requires_waitpid_success_after_interleaving(self):
        output = clean_shutdown('exit') + (
            'I am the parent. Forking the child...\nexit pass.\n'
            '[Verify Exit] pid=3 code=-66436\n'
            '[Verify Exit] pid=2 code=0\n')
        self.assertIn('waitpid_success', validate_output('exit', output)['failures'])

    def test_exit_observer_may_start_inside_a_user_output_line(self):
        output = clean_shutdown('exit') + (
            'I am the parent. Forking the child...\n'
            'I am the child.[Verify Exit] pid=3 code=-66436\n'
            '\nwaitpid 3 ok.\nexit pass.\n'
            '[Verify Exit] pid=2 code=0\n')
        result = validate_output('exit', output)
        self.assertTrue(result['passed'], result['failures'])
        self.assertEqual(len(result['observed_exits']), 2)

    def test_unknown_program_is_explicitly_rejected(self):
        self.assertIn('supported_program',
                      validate_output('unknown', clean_shutdown('unknown'))['failures'])

    def test_existing_17_logs_do_not_claim_unobserved_status_or_new_elf_case(self):
        evidence = Path(__file__).resolve().parents[1] / 'report/evidence'
        logs = [path for path in evidence.glob('final-users-gcc13-*.log')
                if path.name != 'final-users-gcc13-build.log']
        self.assertEqual(len(logs), 17)
        for path in logs:
            program = path.name[len('final-users-gcc13-'):-len('.log')]
            with self.subTest(program=program):
                result = validate_output(program, path.read_text(encoding='utf-8'),
                                         require_exit_status=False)
                expected_missing = []
                if program == 'exectest' and 'exectest: zero-sized segment with file data rejected.' not in path.read_text(encoding='utf-8'):
                    expected_missing = ['program_output: exectest: zero-sized segment with file data rejected.']
                self.assertEqual(result['failures'], expected_missing)
                self.assertFalse(result['exit_status_observed'])


if __name__ == '__main__':
    unittest.main()
