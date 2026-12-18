"""Reject partial fault matrices and inactive target assertion controls.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location('control_dos',Path(__file__).with_name('test-native-control-dos.py'))
observer = importlib.util.module_from_spec(spec); spec.loader.exec_module(observer)


class ReceiptTests(unittest.TestCase):
    def setUp(self):
        self.lines = [
            'CONTROL_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE',
            'Native control PASS: three DAC models, 1213 injected I/O failures/retries, cleanup and timeout cases',
            'Native fixed-mode host PASS: three DACs, timing/CLUT, GPU fill/clip model, 815 setup failures/retries',
            'Native post-effect errors PASS: startup=1213 mode=815 shutdown=27; cleanup, no-IO quarantine and reentry',
            'Native combined errors PASS: 260 timeout/cleanup pairs, before/after effects, failed retry, retained original cause and reentry',
            'CONTROL_DOS=PASS POST_EFFECT=2055 COMBINED=260 POINTERS=32',
        ]
        self.negative = self.lines[0]+'\nCONTROL_NEGATIVE=ARMED\n'
        self.errors = 'Assertion failed at device.c line 1, function write32: m->config & 1U\n'

    def reject(self,lines):
        with self.assertRaises(ValueError): observer.validate_log('\n'.join(lines)+'\n')

    def test_complete_lf_and_crlf(self):
        for newline in ('\n','\r\n'): observer.validate_log(newline.join(self.lines)+newline)

    def test_each_line_required(self):
        for i in range(len(self.lines)):
            with self.subTest(i=i): self.reject(self.lines[:i]+self.lines[i+1:])

    def test_no_duplicates(self):
        for i in range(len(self.lines)):
            with self.subTest(i=i): self.reject(self.lines[:i]+[self.lines[i]]+self.lines[i:])

    def test_order_matters(self):
        self.lines[2],self.lines[3] = self.lines[3],self.lines[2]
        self.reject(self.lines)

    def test_wrong_counts_layout_or_scope(self):
        for old,new in [('1213','1212'),('815','814'),('shutdown=27','shutdown=26'),
                        ('260','259'),('2055','2054'),('POINTERS=32','POINTERS=64'),
                        ('CPU=I486','CPU=PENTIUM'),('RENDERING=NONE','RENDERING=NATIVE')]:
            with self.subTest(old=old): self.reject([s.replace(old,new) for s in self.lines])

    def test_summary_alone_or_extra_failure(self):
        self.reject(self.lines[-1:]); self.reject(self.lines+['CONTROL_FAIL'])

    def test_actual_negative(self):
        observer.validate_negative(self.negative,self.errors,'EXPECTED_FAILURE\n')
        observer.validate_negative(self.negative,self.errors.replace('at device.c','at C:\\TEST\\device.c'),
                                   'EXPECTED_FAILURE\r\n')

    def test_negative_requires_arming_and_no_success(self):
        for text in (self.lines[0]+'\n', self.negative+'CONTROL_NEGATIVE=UNEXPECTED_SUCCESS\n',
                     self.negative.replace('ARMED','PASS')):
            with self.subTest(text=text), self.assertRaises(ValueError):
                observer.validate_negative(text,self.errors,'EXPECTED_FAILURE')

    def test_negative_requires_guest_nonzero(self):
        for status in ('','UNEXPECTED_SUCCESS','OK'):
            with self.subTest(status=status), self.assertRaises(ValueError):
                observer.validate_negative(self.negative,self.errors,status)

    def test_negative_requires_exact_assertion(self):
        for errors in ('','Assertion failed at unrelated.c: board != NULL',
                       'IO_ERROR: m->config & 1U','Unrelated assertion: m->config & 1U',
                       self.errors.replace('write32','read32'), self.errors.replace('device.c','other.c')):
            with self.subTest(errors=errors), self.assertRaises(ValueError):
                observer.validate_negative(self.negative,errors,'EXPECTED_FAILURE')


if __name__ == '__main__': unittest.main()
