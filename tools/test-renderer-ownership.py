"""Ownership inventory controls; no compiler, assets or emulator required.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import importlib.util
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('ownership',Path(__file__).with_name('renderer-ownership.py'))
ownership = importlib.util.module_from_spec(spec); spec.loader.exec_module(ownership)


class InventoryTests(unittest.TestCase):
    def test_comments_and_literals_are_not_code(self):
        text = '/* R_Fake()\nvid.buffer */\n"Draw_Fake()"; \'x\'; // VID_Fake()\nR_Real(vid . buffer);'
        refs = list(ownership.references(text))
        self.assertEqual([r['symbol'] for r in refs],['R_Real','vid.buffer'])
        self.assertEqual([r['line'] for r in refs],[4,4])
        self.assertTrue(refs[0]['followedByParen'])

    def test_aliases_conditionals_and_assembly_decoration(self):
        text = '#define R_Foo R_Foo_C\n#if SELECT\n.set _R_Bar,_R_Bar_ASM # R_Fake\ncall C(R_Baz)\n#endif\n'
        refs = list(ownership.references(text,True))
        self.assertEqual([r['symbol'] for r in refs],['R_Foo','R_Foo_C','R_Bar','R_Bar_ASM','R_Baz'])
        self.assertEqual([r['aliasDirective'] for r in refs],[True,True,True,True,False])

    def test_fixture_and_native_are_separate_domains(self):
        self.assertEqual(ownership.domain('src/tests/bench486/a.c'),'fixture')
        self.assertEqual(ownership.domain('src/renderer/native/a.c'),'native-device')
        self.assertEqual(ownership.domain('src/renderer/r_native_bsp.c'),'native-engine')
        self.assertEqual(ownership.domain('src/client/draw.c'),'software-draw')

    def test_assembly_vid_base_and_public_labels_are_visible(self):
        refs=list(ownership.references('_R_RenderView:\n movl _vid+20,%eax\n',True))
        self.assertEqual([r['symbol'] for r in refs],['R_RenderView','vid'])
        self.assertTrue(refs[0]['assemblyLabel'])

    def test_inventory_and_rejected_source_ownership(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name in ('src/client/host.c','src/network/included.c','src/renderer/native/device.c',
                         'src/renderer/r_native_bridge.c'):
                p=root/name; p.parent.mkdir(parents=True,exist_ok=True); p.write_text('R_Init();\n')
            flags = {'cSources':['host.c'],'assemblySources':[],'includedCSources':['included.c']}
            report=ownership.collect(root,{'test':flags})
            self.assertEqual(report['summary']['rendererReferences'],4)
            self.assertEqual(report['softwareProfiles']['test']['textuallyIncludedC'],['src/network/included.c'])
            for key,name in [('cSources','device.c'),('cSources','r_native_bridge.c'),('cSources','missing.c'),
                             ('includedCSources','device.c'),('includedCSources','r_native_bridge.c'),('includedCSources','host.c')]:
                changed={**flags,key:[name]}
                with self.assertRaises(ValueError): ownership.collect(root,{'test':changed})
            (root/'src/network/host.c').write_text('')
            with self.assertRaisesRegex(ValueError,'ambiguous'): ownership.collect(root,{'test':flags})

    def test_c_and_assembly_object_collision_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory); (root/'src').mkdir()
            for name in ('render.c','render.s'): (root/'src'/name).write_text('')
            flags={'cSources':['render.c'],'assemblySources':['render.s'],'includedCSources':[]}
            with self.assertRaisesRegex(ValueError,'Colliding'): ownership.collect(root,{'test':flags})


if __name__ == '__main__': unittest.main()
