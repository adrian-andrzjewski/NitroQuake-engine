"""Reject incomplete target lightmap output and false oracle-negative receipts.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location('lightmap_dos',Path(__file__).with_name('test-lightmap-dos.py'))
observer = importlib.util.module_from_spec(spec); spec.loader.exec_module(observer)


class ReceiptTests(unittest.TestCase):
    def setUp(self):
        self.lines = ['LIGHTMAP_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE',
                      'LIGHTMAP_LAYOUT POINTERS=32 SURFACE=64 DRAWSURF=44 PASS']
        for pc in (24,53,64):
            for rc in range(4):
                self.lines += ['PASS: 322 CPU lighting oracle/guard checks',
                               f'LIGHTMAP_CASE PATH=C PC={pc} RC={rc} CHECKS=322 PASS']
        self.lines += ['LIGHTMAP_DOS=PASS PATH=C CHECKS=3864 CW=RESTORED']
        self.negative = self.lines[0]+'\nLIGHTMAP_NEGATIVE=ARMED\n'
        self.error = ('negative-oracle sample 0: got 16320 expected 0\n'
                      'negative-oracle: lightmap oracle mismatch (line 42)\n')

    def reject(self,lines):
        with self.assertRaises(ValueError): observer.validate_log('\n'.join(lines)+'\n')

    def test_complete_lf_crlf(self):
        for nl in ('\n','\r\n'): observer.validate_log(nl.join(self.lines)+nl)

    def test_asm_leaf_protocol_and_cross_selection(self):
        for nl in ('\n','\r\n'):
            c = nl.join(self.lines)+nl
            asm = c.replace('PATH=C','PATH=ASM_LEAVES')
            observer.validate_log(asm,'ASM_LEAVES')
            for text,path in ((c,'ASM_LEAVES'),(asm,'C'),(c,'UNKNOWN')):
                with self.subTest(path=path),self.assertRaises(ValueError): observer.validate_log(text,path)

    def test_each_line_required(self):
        for i in range(len(self.lines)):
            with self.subTest(i=i): self.reject(self.lines[:i]+self.lines[i+1:])

    def test_abi_protocol_requires_each_call_control_record(self):
        lines = self.lines[:2]
        for index,pc in enumerate((24,53,64)):
            for rc in range(4):
                at = 2+2*(index*4+rc)
                lines += self.lines[at:at+2]+[f'LIGHTMAP_ABI PATH=C PC={pc} RC={rc} CALLS=74 CONTROLS=9 PASS']
        lines += ['LIGHTMAP_DOS=PASS PATH=C CHECKS=3864 ABI_CALLS=888 ABI_CONTROLS=108 CW=RESTORED']
        observer.validate_log('\n'.join(lines)+'\n','C',True)
        observer.validate_log('\r\n'.join(lines).replace('PATH=C','PATH=ASM_LEAVES')+'\r\n','ASM_LEAVES',True)
        for i in range(len(lines)):
            with self.subTest(i=i),self.assertRaises(ValueError):
                observer.validate_log('\n'.join(lines[:i]+lines[i+1:]),'C',True)
        for old,new in [('CALLS=74','CALLS=73'),('CONTROLS=9','CONTROLS=8'),
                        ('ABI_CALLS=888','ABI_CALLS=887'),('ABI_CONTROLS=108','ABI_CONTROLS=107')]:
            with self.subTest(old=old),self.assertRaises(ValueError):
                observer.validate_log('\n'.join(lines).replace(old,new),'C',True)
        with self.assertRaises(ValueError): observer.validate_log('\n'.join(lines),'C',False)
        with self.assertRaises(ValueError): observer.validate_log('\n'.join(self.lines),'C',True)

    def test_no_duplicate_lines(self):
        for i in range(len(self.lines)):
            with self.subTest(i=i): self.reject(self.lines[:i]+[self.lines[i]]+self.lines[i:])

    def test_order_matters(self):
        self.lines[3],self.lines[5] = self.lines[5],self.lines[3]
        self.reject(self.lines)

    def test_wrong_layout_count_control_or_scope(self):
        for old,new in [('POINTERS=32','POINTERS=64'),('SURFACE=64','SURFACE=72'),
                        ('DRAWSURF=44','DRAWSURF=48'),('PC=24','PC=53'),('RC=3','RC=0'),
                        ('CHECKS=322','CHECKS=321'),('CHECKS=3864','CHECKS=3863'),
                        ('CW=RESTORED','CW=CHANGED'),('RENDERING=NONE','RENDERING=NATIVE')]:
            with self.subTest(old=old): self.reject([s.replace(old,new) for s in self.lines])

    def test_summary_alone_or_extra_failure(self):
        self.reject(self.lines[-1:]); self.reject(self.lines+['LIGHTMAP_FAIL'])

    def test_actual_negative(self):
        observer.validate_negative(self.negative,self.error,'EXPECTED_FAILURE\r\n')

    def test_negative_must_be_armed_and_stop(self):
        for text in (self.lines[0]+'\n',self.negative+'LIGHTMAP_NEGATIVE=UNEXPECTED_SUCCESS\n'):
            with self.subTest(text=text),self.assertRaises(ValueError):
                observer.validate_negative(text,self.error,'EXPECTED_FAILURE')

    def test_negative_requires_failure_status(self):
        for status in ('','UNEXPECTED_SUCCESS','OK'):
            with self.subTest(status=status),self.assertRaises(ValueError):
                observer.validate_negative(self.negative,self.error,status)

    def test_negative_requires_target_mismatch(self):
        for error in ('',self.error.replace('16320','16319'),self.error.splitlines()[0],
                      self.error.replace('negative-oracle','other-case'),self.error+'Unexpected failure\n'):
            with self.subTest(error=error),self.assertRaises(ValueError):
                observer.validate_negative(self.negative,error,'EXPECTED_FAILURE')


if __name__ == '__main__': unittest.main()
