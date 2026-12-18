"""Inventory renderer references and current build ownership without changing code.

This is a lexical review aid, not a preprocessed call graph or pointer analysis.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import bisect
import hashlib
import json
from pathlib import Path
import re
import tempfile

from _nq import dump_flags

ROOT = Path(__file__).resolve().parents[1]
SUFFIXES = {'.c', '.h', '.s', '.inc'}
SYMBOL = re.compile(r'\b_?(?:R_|D_|VID_|Draw_)[A-Za-z0-9_]+\b')
BUFFER = re.compile(r'\bvid\s*\.\s*(?:buffer|conbuffer|direct|rowbytes|conrowbytes)\b|'
    r'\b_?vid\b(?!\s*\.)|'
    r'\b_?(?:d_viewbuffer|d_pzbuffer|d_scantable|d_zspantable|r_warpbuffer|'
    r'd_screenwidth|screenwidth|surfcache)\b')
MASK = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'', re.S)
CPP = re.compile(r'\s*#\s*(?:include|define|undef|if|ifdef|ifndef|elif|else|endif|error|pragma|line)\b')


def require(condition, message):
    if not condition:
        raise ValueError(message)


def code_text(text, assembly=False):
    # Preserve offsets/newlines so each match links back to the original bytes.
    text = MASK.sub(lambda m: ''.join('\n' if c == '\n' else ' ' for c in m[0]), text)
    if assembly:
        lines = []
        for line in text.splitlines(keepends=True):
            comment = line.find('#')
            if comment >= 0 and not CPP.match(line):
                line = line[:comment] + ''.join('\n' if c == '\n' else ' ' for c in line[comment:])
            lines.append(line)
        text = ''.join(lines)
    return text


def domain(name):
    if name.startswith('src/tests/'):
        return 'fixture'
    if name.startswith('src/renderer/native/'):
        return 'native-device'
    if name.startswith('src/renderer/r_native_'):
        return 'native-engine'
    if name.startswith('src/renderer/'):
        return 'software-renderer-with-shared-candidates'
    if name.startswith('src/video/'):
        return 'software-video'
    if name == 'src/client/draw.c':
        return 'software-draw'
    if name.startswith('src/client/'):
        return 'client-mixed'
    return 'engine-review'


def references(text, assembly=False):
    code = code_text(text, assembly)
    starts = [0] + [m.end() for m in re.finditer('\n', code)]
    for kind, pattern in (('renderer-identifier', SYMBOL), ('buffer-or-stride', BUFFER)):
        for match in pattern.finditer(code):
            line = bisect.bisect_right(starts, match.start())
            end = code.find('\n', match.end())
            line_text = code[starts[line-1]:end if end >= 0 else len(code)].strip()
            alias = bool(re.match(r'#\s*define\b|\.(?:set|equ|equiv)\b', line_text))
            yield {'kind': kind, 'spelling': match[0],
                'symbol': re.sub(r'\s+', '', match[0]).lstrip('_'), 'line': line,
                'column': match.start()-starts[line-1]+1,
                'aliasDirective': alias,
                'assemblyLabel': assembly and bool(re.match(r'\s*:', code[match.end():])),
                'followedByParen': bool(re.match(r'\s*\(', code[match.end():]))}


def collect(root, profiles):
    root = root.resolve()
    source = (root/'src').resolve()
    files = sorted(p for p in source.rglob('*') if p.is_file() and p.suffix.lower() in SUFFIXES)
    require(files, 'Empty source inventory')
    for p in files:
        require(p.resolve().is_relative_to(source), 'Source escapes the source root: '+str(p))
    units = {p.relative_to(root).as_posix(): p for p in files if p.suffix.lower() in {'.c','.s'}}
    basenames = {}
    for name in units:
        basenames.setdefault(Path(name).name.casefold(), []).append(name)
    groups = {}
    for profile, flags in profiles.items():
        selected = []
        for name in flags['cSources'] + flags['assemblySources']:
            candidates = basenames.get(name.casefold(), [])
            require(len(candidates) == 1, 'Missing/ambiguous selected source: '+name)
            require(not domain(candidates[0]).startswith('native-'), 'Native source selected by software: '+name)
            selected.append(candidates[0])
        stems = [Path(n).stem.casefold() for n in selected]
        require(len(stems) == len(set(stems)), 'Colliding software object basenames: '+profile)
        included = []
        for name in flags['includedCSources']:
            candidates = basenames.get(name.casefold(), [])
            require(len(candidates) == 1 and candidates[0] not in selected,
                'Missing/ambiguous/standalone textual include: '+name)
            require(not domain(candidates[0]).startswith('native-'), 'Native textual software include: '+name)
            included.append(candidates[0])
        groups[profile] = {'translationUnits': selected, 'textuallyIncludedC': included}
    inputs, refs = {}, []
    for p in files:
        name = p.relative_to(root).as_posix()
        data = p.read_bytes()
        inputs[name] = hashlib.sha256(data).hexdigest()
        for ref in references(data.decode('utf-8'), p.suffix.lower() in {'.s','.inc'}):
            refs.append({'file': name, 'domain': domain(name), **ref})
    return {'schemaVersion': 1, 'scope': 'Lexical references before preprocessing; not a call graph, '
        'alias expansion, pointer-flow proof or accepted hardware engine source set',
        'inputSha256': inputs,
        'units': [{'path': n, 'domain': domain(n)} for n in units],
        'softwareProfiles': groups, 'references': refs,
        'summary': {'sourceFiles': len(files), 'translationUnits': len(units),
            'rendererReferences': sum(r['kind']=='renderer-identifier' for r in refs),
            'bufferReferences': sum(r['kind']=='buffer-or-stride' for r in refs),
            'aliasReferences': sum(r['aliasDirective'] for r in refs)}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, help='New JSON file; never overwrite existing evidence')
    args = parser.parse_args()
    try:
        profiles = {n: dump_flags('-Configuration',n) for n in ('i486-release','c-reference')}
        report = collect(ROOT, profiles)
        report['toolSha256'] = hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
        output = args.output
        if output is None:
            (ROOT/'out').mkdir(exist_ok=True)
            output = Path(tempfile.mkdtemp(prefix='renderer-ownership-',dir=ROOT/'out'))/'inventory.json'
        with output.open('x', encoding='utf-8', newline='\n') as stream:
            json.dump(report,stream,indent=2); stream.write('\n')
        print(json.dumps({'pass':True, 'report':str(output), **report['summary']}))
    except (OSError, ValueError, RuntimeError, KeyError) as error:
        parser.exit(1,str(error)+'\n')


if __name__ == '__main__':
    main()
