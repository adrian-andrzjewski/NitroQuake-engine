"""Reject partial, reordered and misleading CPU visibility observer output.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location('visibility_dos',Path(__file__).with_name('test-visibility-dos.py'))
observer = importlib.util.module_from_spec(spec); spec.loader.exec_module(observer)


class ReceiptTests(unittest.TestCase):
    def setUp(self):
        self.lines = ['VISIBILITY_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE','VISIBILITY_ABI_CONTROLS=5 PASS']
        self.lines += [f'VISIBILITY_CASE PATH={path} PC={pc} RC={rc} CASES=792 CALLS=2376 PASS'
                       for path in ('C','ASM') for pc in (24,53,64) for rc in range(4)]
        self.lines += ['VISIBILITY_DOS=PASS CASES=19008 CALLS=57024 ABI=PASS CW=RESTORED LEAF=48']

    def reject(self,lines):
        with self.assertRaises(ValueError): observer.validate_log('\n'.join(lines)+'\n')

    def test_complete_lf_and_crlf(self):
        for newline in ('\n','\r\n'): observer.validate_log(newline.join(self.lines)+newline)

    def test_each_line_required(self):
        for i in range(len(self.lines)):
            with self.subTest(i=i): self.reject(self.lines[:i]+self.lines[i+1:])

    def test_no_duplicate_lines(self):
        for i in range(len(self.lines)):
            with self.subTest(i=i): self.reject(self.lines[:i]+[self.lines[i]]+self.lines[i:])

    def test_order_matters(self):
        self.lines[3],self.lines[4] = self.lines[4],self.lines[3]
        self.reject(self.lines)

    def test_wrong_observations(self):
        for old,new in [('LEAF=48','LEAF=56'),('ABI_CONTROLS=5','ABI_CONTROLS=0'),
                        ('CALLS=2376','CALLS=2375'),('PC=24','PC=53'),('RENDERING=NONE','RENDERING=NATIVE')]:
            with self.subTest(old=old): self.reject([s.replace(old,new) for s in self.lines])

    def test_fail_or_extra_line(self):
        self.reject(self.lines+['VISIBILITY_FAIL LINE=1'])

    def test_summary_alone(self): self.reject(self.lines[-1:])


if __name__ == '__main__': unittest.main()
