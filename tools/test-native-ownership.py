"""Fail-closed source/group/provenance controls before any native tool runs.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import copy
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch


def module(name):
    spec=importlib.util.spec_from_file_location(name.replace('-','_'),Path(__file__).with_name(name+'.py'))
    result=importlib.util.module_from_spec(spec); spec.loader.exec_module(result); return result


builder=module('build-native')
diagnostic=module('build-native-diagnostic')


class OwnershipTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)
        self.config={'schemaVersion':4,'cpuTarget':'i486',
            'cFlags':['-march=i486','-mtune=i486','-mfpmath=387','-ffreestanding'],
            'sources':['src/renderer/native/core.c'], 'headers':['src/renderer/native/core.h'],
            'dosSources':['src/renderer/native/dos.c'], 'dosHeaders':['src/renderer/native/dos.h'],
            'engineSources':['src/renderer/r_native_bridge.c'], 'engineHeaders':['src/renderer/r_native_bridge.h'],
            'runtimeSources':['src/renderer/r_native_runtime.c'], 'runtimeHeaders':['src/renderer/r_native_runtime.h']}
        self.origins=[]
        for name in sum([self.config[g] for g in ('sources','headers','dosSources','dosHeaders','engineSources','engineHeaders','runtimeSources','runtimeHeaders')],[]):
            self.add(name)
        (self.root/'tools').mkdir()

    def add(self,name):
        p=self.root/name; p.parent.mkdir(parents=True,exist_ok=True); p.write_text('/* synthetic fixture */\n')
        self.origins.append({'path':name,'license':'GPL-2.0-or-later',
            'origin':'First-party synthetic control','evidence':'Not built or shipped'})

    def write(self):
        path=self.root/'tools/native-reference'; path.mkdir(exist_ok=True)
        (path/'port-origins.json').write_text(json.dumps({'schemaVersion':1,'files':self.origins}))
        (self.root/'tools/native-build.json').write_text(json.dumps(self.config))

    def check(self):
        self.write(); return builder.native_inputs(self.config,self.root)

    def test_complete_groups(self):
        self.assertEqual(len(self.check()),8)

    def test_unlisted_engine_code(self):
        self.check()
        for suffix in ('.c','.h','.s','.inc','.cpp','.asm'):
            with self.subTest(suffix=suffix):
                p=self.root/('src/renderer/r_native_extra'+suffix); p.write_text('')
                with self.assertRaisesRegex(ValueError,'Unowned'): builder.native_inputs(self.config,self.root)
                p.unlink()

    def test_engine_group_paths_and_missing_ownership(self):
        original=copy.deepcopy(self.config)
        for name in ('src/renderer/r_main.c','src/renderer/native/dos.c',
                     'src/renderer/../renderer/r_native_bridge.c','src/renderer/r_native_.c',
                     'src/renderer/r_native_Bridge.c'):
            self.config=copy.deepcopy(original); self.config['engineSources']=[name]
            with self.subTest(name=name), self.assertRaisesRegex(ValueError,'Unapproved'): self.check()
        self.config=copy.deepcopy(original); del self.config['engineHeaders']
        with self.assertRaisesRegex(ValueError,'ownership group'): self.check()

    def test_engine_device_object_collision(self):
        name='src/renderer/native/r_native_bridge.c'; self.add(name)
        self.config['sources'].append(name)
        with self.assertRaisesRegex(ValueError,'colliding'): self.check()

    def test_unlisted_code(self):
        self.check()
        for suffix in ('.c','.h','.s','.inc','.cpp','.asm'):
            with self.subTest(suffix=suffix):
                p=self.root/('src/renderer/native/extra'+suffix); p.write_text('')
                with self.assertRaisesRegex(ValueError,'Unowned'): builder.native_inputs(self.config,self.root)
                p.unlink()

    def test_missing_or_duplicate_group_ownership(self):
        self.config['dosSources']=[]
        with self.assertRaisesRegex(ValueError,'Unowned'): self.check()
        self.config['dosSources']=self.config['sources'][:]
        with self.assertRaisesRegex(ValueError,'Duplicate'): self.check()

    def test_source_header_group_mismatch(self):
        self.config['dosSources']=self.config['dosHeaders'][:]
        with self.assertRaisesRegex(ValueError,'Unapproved'): self.check()

    def test_paths_must_be_canonical_inside_native(self):
        original=copy.deepcopy(self.config)
        for name in ('src/renderer/native/../native/core.c','src/renderer/native//core.c',
                     '../outside.c','C:/outside.c','src/renderer/native\\core.c'):
            with self.subTest(path=name):
                self.config=copy.deepcopy(original); self.config['sources']=[name]
                with self.assertRaisesRegex(ValueError,'Unapproved'): self.check()

    def test_missing_file(self):
        (self.root/self.config['dosHeaders'][0]).unlink()
        with self.assertRaisesRegex(ValueError,'Missing'): self.check()

    def test_cross_group_object_collision(self):
        name='src/renderer/native/platform/core.c'; self.add(name)
        self.config['dosSources'].append(name)
        with self.assertRaisesRegex(ValueError,'colliding'): self.check()

    def test_origin_coverage(self):
        self.origins.pop()
        with self.assertRaisesRegex(ValueError,'Incomplete'): self.check()

    def test_unknown_or_blank_origin(self):
        for key,value in [('license','unknown'),('origin',' '),('evidence',None)]:
            original=copy.deepcopy(self.origins); self.origins[0][key]=value
            with self.assertRaisesRegex(ValueError,'Unreviewed'): self.check()
            self.origins=original

    def test_group_types_and_schema(self):
        original=copy.deepcopy(self.config)
        for key,value in [('dosSources',None),('headers','core.h'),('sources',[None]),('schemaVersion',1)]:
            self.config=copy.deepcopy(original); self.config[key]=value
            with self.assertRaises(ValueError): self.check()

    def test_baseline_flags_apply_to_all_native_consumers(self):
        self.config['cFlags'].remove('-march=i486')
        with self.assertRaisesRegex(ValueError,'baseline'): self.check()

    def test_diagnostic_object_name_collision(self):
        with self.assertRaisesRegex(ValueError,'colliding'):
            builder.check_object_names(['src/renderer/native/native-diagnostic.c','tools/native-diagnostic.c'])

    def test_both_builders_reject_before_tool_discovery_or_output(self):
        (self.root/'src/renderer/native/unowned.c').write_text('')
        (self.root/'tools/native-diagnostic.c').write_text('puts("NQCTRL_VERSION=44");\n')
        self.write()
        output=self.root/'output'
        with patch.object(builder,'ROOT',self.root), patch.object(builder,'module',side_effect=AssertionError('Tool discovery')):
            with self.assertRaisesRegex(ValueError,'Unowned'): builder.build(output)
        def load(name):
            if name=='build-native': return builder
            raise AssertionError('Tool discovery: '+name)
        with patch.object(diagnostic,'ROOT',self.root), patch.object(diagnostic,'module',side_effect=load):
            with self.assertRaisesRegex(ValueError,'Unowned'): diagnostic.build(output)
        self.assertFalse(output.exists())


if __name__ == '__main__': unittest.main()
