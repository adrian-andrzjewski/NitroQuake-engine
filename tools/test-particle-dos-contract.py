"""Reject partial or misleading DOS particle-observer receipts.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location('particle_dos', Path(__file__).with_name('test-particle-dos.py'))
observer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(observer)


class ReceiptTests(unittest.TestCase):
    def setUp(self):
        self.lines = ['PARTICLE_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE']
        for path in ('C', 'ASM'):
            for pc in (24, 53, 64):
                for rc in range(4):
                    self.lines.append(f'PARTICLE_CASE PATH={path} PC={pc} RC={rc} SEQUENCES=2 FRAMES=8 PASS')
            self.lines.append(f'PARTICLE_GRAVITY PATH={path} VALUE=800 PC=53 RC=0 PASS')
        self.lines.append('PARTICLE_DOS=PASS CASES=24 SEQUENCES=52 FRAMES=208 X87=RESTORED LAYOUT=40')

    def reject(self, lines):
        with self.assertRaises(ValueError):
            observer.validate_log('\n'.join(lines)+'\n')

    def test_complete_lf_and_dos_crlf(self):
        for newline in ('\n', '\r\n'):
            observer.validate_log(newline.join(self.lines)+newline)

    def test_summary_alone(self):
        self.reject(self.lines[-1:])

    def test_missing_case(self):
        self.reject(self.lines[:8]+self.lines[9:])

    def test_duplicate_case(self):
        self.reject(self.lines[:8]+[self.lines[8]]+self.lines[8:])

    def test_reordered(self):
        self.lines[5], self.lines[6] = self.lines[6], self.lines[5]
        self.reject(self.lines)

    def test_wrong_precision(self):
        self.lines[1] = self.lines[1].replace('PC=24', 'PC=53')
        self.reject(self.lines)

    def test_missing_gravity_case(self):
        self.reject([s for s in self.lines if 'GRAVITY PATH=ASM' not in s])

    def test_fail_line(self):
        self.reject(self.lines+['PARTICLE_FAIL LINE=99'])

    def test_rendering_claim(self):
        self.lines[0] = self.lines[0].replace('RENDERING=NONE', 'RENDERING=NATIVE')
        self.reject(self.lines)

    def test_wrong_layout(self):
        self.lines[-1] = self.lines[-1].replace('LAYOUT=40', 'LAYOUT=48')
        self.reject(self.lines)


if __name__ == '__main__':
    unittest.main()
