"""Check CPU-observer proof binding, preflight identity and failure receipts.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import copy
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import _dos_observer as observer


class ObserverTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        (self.root/'src').mkdir()
        for name in ('input.c', 'header.h', 'image.exe', 'src/cwsdpmi.exe'):
            (self.root/name).write_text(name)
        self.project = ['generated.c','emitted.s','project.obj','project-proof.json']
        for name in self.project: (self.root/name).write_text(name)
        self.linked = dict(pass_=True, sourceBoundCodeData=True, cpuTarget='i486',
            executableSha256=observer.sha(self.root/'image.exe'))
        self.linked['pass'] = self.linked.pop('pass_')
        for group, key in [('actualRelocatedIsa','report'), ('embeddedStartupIsa','proof'), ('externalDpmiProvider','proof')]:
            path = self.root/(group+'.json')
            path.write_text('{}')
            self.linked[group] = {key:str(path),key+'Sha256':observer.sha(path),
                'instructionExemptions':0,'instructionCount':1}
        self.linked['actualRelocatedIsa']['sourceBound'] = True
        self.linked['embeddedStartupIsa']['exactFinalBytes'] = True
        self.linked['externalDpmiProvider'].update(exactMaintainedProvider=True,
            executableSha256=observer.sha(self.root/'src/cwsdpmi.exe'))
        self.linked['observerProjectInputSha256'] = {str(self.root/n):observer.sha(self.root/n) for n in self.project}
        self.manifest = dict(passed=True,kind='dos-test-observer',renderer='none',
            executable=str(self.root/'image.exe'),executableSha256=observer.sha(self.root/'image.exe'),
            linkedProof=str(self.root/'linked.json'),
            inputSha256={'input.c':observer.sha(self.root/'input.c')},
            compilerHeaderSha256={str(self.root/'header.h'):observer.sha(self.root/'header.h')})
        self.bind()
        self.profile = self.root/'profile.conf'
        self.profile.write_text('[cpu]\ncore=normal\ncputype=486\nfpu=387\n[sdl]\noutput=surface\n'
                                '[voodoo]\nglide=false\nvoodoo_card=software\n')
        self.output = self.root/'output'
        self.output.mkdir()
        self.dosbox = self.root/'dosbox.exe'; self.dosbox.write_text('emulator')

    def bind(self):
        path = self.root/'linked.json'; path.write_text(json.dumps(self.linked))
        self.manifest['linkedProofSha256'] = observer.sha(path)

    def snapshot(self):
        return observer.snapshot(self.root,self.manifest,'dos-test-observer','passed')

    def run_observer(self, validate=lambda drive: {}):
        (self.output/'manifest.json').write_text(json.dumps(self.manifest))
        return observer.run(self.root,self.output,self.manifest,self.dosbox,self.profile,5,
            kind='dos-test-observer',manifest_name='manifest.json',success_key='passed',
            executable_name='TEST.EXE',log_name='TEST.TXT',status_name='TEST.STA',validate=validate,scope='unit fixture')

    def test_complete_snapshot(self):
        self.assertEqual(self.snapshot(),(self.root/'image.exe',self.manifest['executableSha256'],
            self.root/'src/cwsdpmi.exe',observer.sha(self.root/'src/cwsdpmi.exe')))

    def test_manifest_kind_and_readiness(self):
        original = copy.deepcopy(self.manifest)
        for key,value in [('passed',False),('renderer','software'),('kind','other')]:
            self.manifest = dict(original,**{key:value})
            with self.subTest(key=key),self.assertRaises(ValueError): self.snapshot()

    def test_current_inputs_and_image_bound(self):
        for name in ('input.c','header.h','image.exe','src/cwsdpmi.exe'):
            path=self.root/name; original=path.read_bytes(); path.write_bytes(original+b'changed')
            with self.subTest(name=name),self.assertRaises(ValueError): self.snapshot()
            path.write_bytes(original)

    def test_direct_proof_binding_and_exemptions(self):
        original = copy.deepcopy(self.linked)
        for group,key in [('actualRelocatedIsa','report'),('embeddedStartupIsa','proof'),('externalDpmiProvider','proof')]:
            path=Path(original[group][key]); original_bytes=path.read_bytes(); path.write_text('changed')
            with self.subTest(group=group),self.assertRaises(ValueError): self.snapshot()
            path.write_bytes(original_bytes)
            self.linked=copy.deepcopy(original); self.linked[group]['instructionExemptions']=1; self.bind()
            with self.subTest(group=group,exempt=True),self.assertRaises(ValueError): self.snapshot()
            self.linked=copy.deepcopy(original); self.bind()

    def test_linked_target_and_final_image(self):
        original=copy.deepcopy(self.linked)
        for key,value in [('pass',False),('sourceBoundCodeData',False),('cpuTarget','i586'),('executableSha256','0'*64)]:
            self.linked=dict(original,**{key:value}); self.bind()
            with self.subTest(key=key),self.assertRaises(ValueError): self.snapshot()

    def test_generated_source_assembly_object_and_proof_bound(self):
        for name in self.project:
            path=self.root/name; original=path.read_bytes(); path.write_bytes(original+b'changed')
            with self.subTest(name=name),self.assertRaisesRegex(ValueError,'project artifact changed'): self.snapshot()
            path.write_bytes(original)

    def test_missing_project_binding_requires_rebuild(self):
        for value in (None,{},[]):
            self.linked['observerProjectInputSha256']=value; self.bind()
            with self.subTest(value=value),self.assertRaisesRegex(ValueError,'rebuild'): self.snapshot()

    def test_project_change_rejects_before_staging_or_launch(self):
        (self.root/'generated.c').write_text('changed generated fixture')
        with patch.object(observer.subprocess,'Popen') as launch:
            with self.assertRaisesRegex(ValueError,'project artifact changed'): self.run_observer()
        launch.assert_not_called()
        self.assertFalse((self.output/'runtime/drive').exists())
        self.assertFalse(json.loads((self.output/'runtime/verification.json').read_text())['passed'])

    def test_copy_race_rejects_before_launch(self):
        original_copy = observer.shutil.copyfile
        def race(source,target):
            source.write_bytes(source.read_bytes()+b'changed after snapshot')
            return original_copy(source,target)
        with patch.object(observer.shutil,'copyfile',side_effect=race),patch.object(observer.subprocess,'Popen') as launch:
            with self.assertRaisesRegex(ValueError,'Staged observer input changed'): self.run_observer()
            launch.assert_not_called()
        self.assertFalse(json.loads((self.output/'runtime/verification.json').read_text())['passed'])

    def capture_fixture(self):
        """Synthetic metadata tests identity capture, not COFF/ISA validity."""
        build=self.root/'capture'; (build/'proofs').mkdir(parents=True)
        (self.root/'tools').mkdir(); policy=self.root/'tools/coff-code-data.py'; policy.write_text('unit policy')
        for name in ('saved.s','marked.s','annotated.obj','merged.json'): (build/name).write_text(name)
        source=build/'saved.c'; source.write_bytes((self.root/'input.c').read_bytes())
        (build/'saved.s').write_bytes((self.root/'emitted.s').read_bytes())
        item=dict(source=str(self.root/'input.c'),assembly=str(self.root/'emitted.s'),
                  object=str(self.root/'project.obj'),handwrittenAssembly=False)
        binding=dict(source=item['source'],sourceSha256=observer.sha(Path(item['source'])),
            object=item['object'],objectSha256=observer.sha(Path(item['object'])),
            builtAssembly=item['assembly'],builtAssemblySha256=observer.sha(Path(item['assembly'])))
        proof=dict(object=item['object'],objectSha256=binding['objectSha256'],
            compilerAssembly=str(build/'saved.s'),compilerAssemblySha256=binding['builtAssemblySha256'],
            source=str(source),sourceSha256=binding['sourceSha256'],handwrittenAssembly=False,
            annotatedAssembly=str(build/'marked.s'),annotatedAssemblySha256=observer.sha(build/'marked.s'),
            annotatedObject=str(build/'annotated.obj'),annotatedObjectSha256=observer.sha(build/'annotated.obj'),
            annotationPolicySha256=observer.sha(policy),allocatedBytesAndRelocationsMatch=True,
            functionEntriesAndDirectTargetsAreCode=True)
        path=build/'proofs/code-data.json'; path.write_text(json.dumps(proof))
        index=dict(projectInputs=1,sourceBindings=[binding],proofs=[str(path)])
        index['pass']=True
        (build/'proofs/proof-index.json').write_text(json.dumps(index))
        (build/'inputs.json').write_text(json.dumps([item]))
        return build,[item],{'objectCodeDataProofJson':str(build/'merged.json')}

    def test_capture_binds_original_saved_and_annotated_artifacts(self):
        build,inputs,linked=self.capture_fixture()
        files=observer.project_snapshot(self.root,build,inputs,linked)
        for name in ('saved.c','saved.s','marked.s','annotated.obj','merged.json','inputs.json','proofs/code-data.json'):
            self.assertEqual(files[str((build/name).resolve())],observer.sha(build/name))
        self.assertIn(str((self.root/'input.c').resolve()),files)
        self.assertIn(str((self.root/'tools/coff-code-data.py').resolve()),files)

    def test_capture_rejects_input_change_during_qualification(self):
        build,inputs,linked=self.capture_fixture()
        (self.root/'input.c').write_text('changed after source proof')
        with self.assertRaisesRegex(ValueError,'project input changed'):
            observer.project_snapshot(self.root,build,inputs,linked)

    def test_capture_rejects_saved_proof_or_policy_change(self):
        build,inputs,linked=self.capture_fixture()
        for path in (build/'saved.c',build/'saved.s',build/'annotated.obj',self.root/'tools/coff-code-data.py'):
            original=path.read_bytes(); path.write_bytes(original+b'changed')
            with self.subTest(path=path),self.assertRaisesRegex(ValueError,'project input changed'):
                observer.project_snapshot(self.root,build,inputs,linked)
            path.write_bytes(original)

    def test_capture_rejects_incomplete_inventory_and_source_mismatch(self):
        build,inputs,linked=self.capture_fixture()
        with self.assertRaisesRegex(ValueError,'No observer project inputs'):
            observer.project_snapshot(self.root,build,[],linked)
        path=build/'proofs/proof-index.json'; original=path.read_bytes()
        index=json.loads(original); index['projectInputs']=2; path.write_text(json.dumps(index))
        with self.assertRaisesRegex(ValueError,'Incomplete observer project proof inventory'):
            observer.project_snapshot(self.root,build,inputs,linked)
        path.write_bytes(original)
        path=build/'proofs/code-data.json'; proof=json.loads(path.read_text()); proof['sourceSha256']='0'*64
        path.write_text(json.dumps(proof))
        with self.assertRaisesRegex(ValueError,'source/proof mismatch'):
            observer.project_snapshot(self.root,build,inputs,linked)

    def test_profile_commands_reject_before_launch(self):
        with self.profile.open('a') as stream: stream.write('[autoexec]\ncommand=unexpected\n')
        with patch.object(observer.subprocess,'Popen') as launch:
            with self.assertRaisesRegex(ValueError,'guest commands'): self.run_observer()
            launch.assert_not_called()
        self.assertFalse(json.loads((self.output/'runtime/verification.json').read_text())['passed'])

    def test_guest_validator_failure_is_retained(self):
        def launch(*args,**kwargs):
            drive=self.output/'runtime/drive'
            for name,value in [('DONE.TXT','COMPLETE'),('TEST.STA','OK'),('TEST.TXT','partial output')]:
                (drive/name).write_text(value)
            kwargs['stderr'].write(b'DOSBox-X version unit-test\n'); kwargs['stderr'].flush()
            class Process:
                def wait(self,timeout): return 0
            return Process()
        def reject(drive): raise ValueError('Missing observer case')
        with patch.object(observer.subprocess,'Popen',side_effect=launch):
            with self.assertRaisesRegex(ValueError,'Missing observer case'): self.run_observer(reject)
        receipt=json.loads((self.output/'runtime/verification.json').read_text())
        self.assertFalse(receipt['passed']); self.assertEqual(receipt['error'],'Missing observer case')


if __name__ == '__main__': unittest.main()
