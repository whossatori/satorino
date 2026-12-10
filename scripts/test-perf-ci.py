# SPDX-FileCopyrightText: 2026 The Satorino authors
# SPDX-License-Identifier: MIT

import argparse
import json
import os
import pathlib
import subprocess
import tempfile
import zipfile

import yaml

parser = argparse.ArgumentParser(description="Test the perf-ci scripts with local fixtures.")
parser.add_argument("--kit", required=True, type=pathlib.Path, help="Path to Run-VariantMeasurements.ps1")
args = parser.parse_args()
repo = pathlib.Path(__file__).resolve().parents[1]
kit = args.kit.resolve()

wf_path = repo / '.github/workflows/satorino-perf-variants.yml'
wf = yaml.load(wf_path.read_text(encoding='utf8'), Loader=yaml.BaseLoader)
assert wf['on']['push']['branches'] == ['perf-ci']
assert wf['on']['workflow_dispatch']['inputs']['ref']['default'] == 'satorino'
assert wf['on']['workflow_dispatch']['inputs']['variants']['default'] == 'all'
assert wf['permissions'] == {'contents': 'read'}
assert all('runner.' not in value for value in wf['jobs']['build']['env'].values())
assert wf['jobs']['build']['strategy']['fail-fast'] == 'false'
assert wf['jobs']['build']['timeout-minutes'] == '150'
assert 'secrets.' not in wf_path.read_text(encoding='utf8')
assert wf['env']['CHATTERINO_REQUIRE_CLEAN_GIT'] == 'On'
steps = {step.get('id'): step for step in wf['jobs']['build']['steps'] if 'id' in step}
unsets = [name for name, step in steps.items() if 'Remove-Item Env:CHATTERINO_REQUIRE_CLEAN_GIT' in step.get('run', '')]
assert unsets == ['test_build', 'benchmark_build']
assert '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL' in steps['configure']['run']
assert steps['configure']['run'].index('/conan_toolchain.cmake")') < steps['configure']['run'].index(
    'set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")'
)
known_uses = {s['uses'] for p in (repo/'.github/workflows').glob('*.yml') if p != wf_path
              for job in (yaml.load(p.read_text(encoding='utf8'), Loader=yaml.BaseLoader) or {}).get('jobs',{}).values()
              for s in job.get('steps',[]) if 'uses' in s}
for job in wf['jobs'].values():
    for step in job['steps']:
        if 'uses' in step:
            assert step['uses'] in known_uses, step['uses']
            if step['uses'].startswith('actions/upload-artifact@'):
                assert step['with']['retention-days'] == '3', step['name']
helper = repo / 'scripts/perf-variant-report.ps1'

def invoke(*args, env=None, cwd=None, expected=0):
    r = subprocess.run(['pwsh', '-NoProfile', *map(str, args)], capture_output=True, text=True, encoding='utf8', errors='replace', env=env, cwd=cwd)
    if (r.returncode == 0) != (expected == 0):
        raise RuntimeError(r.stdout + r.stderr)
    return r.stdout + r.stderr

def write(p, text):
    pathlib.Path(p).write_text(text, encoding='utf8')

def archive(p, entries):
    with zipfile.ZipFile(p, 'w') as z:
        for k, v in entries.items(): z.writestr(k, v)

with tempfile.TemporaryDirectory(prefix='satorino-ci-validate-') as td:
    root = pathlib.Path(td)
    blocks = root / 'blocks'
    blocks.mkdir()
    pscount = 0
    for job in wf['jobs'].values():
        for step in job['steps']:
            if 'run' in step:
                pscount += 1
                write(blocks / f'{pscount}.ps1', step['run'])
    write(blocks / 'helper.ps1', helper.read_text(encoding='utf8'))
    write(blocks / 'kit.ps1', kit.read_text(encoding='utf8'))
    parser = root / 'parse.ps1'
    write(parser, '''param($dir)
$ErrorActionPreference = 'Stop'
foreach ($item in Get-ChildItem -LiteralPath $dir -Filter '*.ps1') {
    $tok = $null; $err = $null
    [System.Management.Automation.Language.Parser]::ParseFile($item.FullName, [ref]$tok, [ref]$err) | Out-Null
    if ($err.Count) { throw "$($item.Name): $($err -join ' | ')" }
}
''')
    invoke('-File', parser, blocks)
    print(f'YAML and {pscount} step scripts plus two PowerShell files parsed.')


    matrix_script = root / 'matrix.ps1'
    write(matrix_script, r"""function git {
    if ($args[0] -eq 'init') { New-Item -ItemType Directory -Path $args[1] | Out-Null }
    if ($args[0] -eq 'rev-parse') { '0123456789012345678901234567890123456789' }
}
""" + wf['jobs']['resolve']['steps'][0]['run'])
    for label, select, expected in [
        ('all','all',['rwdi-nolto','rel-nolto','rwdi-lto','rel-lto']),
        ('subset','rwdi-nolto, rel-lto',['rwdi-nolto','rel-lto']),
        ('invalid','bogus',None)
    ]:
        temp = root / ('matrix-' + label)
        temp.mkdir()
        output = temp / 'output.txt'
        env = dict(os.environ, RUNNER_TEMP=str(temp), GITHUB_OUTPUT=str(output), REQUESTED_REF='satorino', REQUESTED_VARIANTS=select)
        invoke('-File', matrix_script, env=env, expected=int(expected is None))
        if expected is not None:
            values = dict(line.split('=',1) for line in output.read_text().splitlines())
            assert [entry['variant'] for entry in json.loads(values['matrix'])['include']] == expected
            assert values['sha7'] == '0123456'
    print('Resolution fixture passed. All variants, subset and invalid selection checked.')

    sha = '1234567890123456789012345678901234567890'
    names = ['rwdi-nolto', 'rel-nolto', 'rwdi-lto', 'rel-lto']
    results = root / 'results'
    for name, multiple in zip(names[:3], [1, 2, 1]):
        node = {
            'context': 'host', 'ref': f'some/1.2#{name}', 'package_id': 'example',
            'rrev': name, 'prev': name,
            'options': {'ssl': 'True', 'shared': 'False'},
            'settings': {'arch': 'x86_64', 'build_type': 'RelWithDebInfo'},
        }
        if name == 'rel-nolto':
            node['options'] = {'shared': 'False', 'ssl': 'True'}
            node['settings'] = {'build_type': 'RelWithDebInfo', 'arch': 'x86_64'}
        if name == 'rwdi-lto':
            node['options']['shared'] = 'True'
        fixture_map = {'node': node}
        d = results / f'perf-variant-{name}-{sha[:7]}'
        d.mkdir(parents=True)
        for file, data in {
            'result.json': {'sha':sha, 'variant':name, 'flags':'success', 'smoke':'success', 'benchmark':'success', 'tests':'success', 'package':'success'},
            'runner.json': {'cpu': f'Example CPU {name}', 'compiler': 'clang version 22', 'qt': '6.12.0'},
            'sizes.json': {'exe_bytes': 20 * multiple, 'zip_bytes': 40 * multiple, 'dlls': 0},
            'conan-graph.json': {'graph': {'nodes': fixture_map}},
            f'benchmark-{name}.json': {'benchmarks': [
               dict(run_name='BM_Example', time_unit='ns', run_type='iteration', cpu_time=i*multiple, real_time=i*multiple*3)
               for i in range(1, 8)
            ] + [dict(run_name='BM_Example', time_unit='ns', run_type='aggregate', cpu_time=99, real_time=0)]},
        }.items():
            write(d / file, json.dumps(data))
        write(d / 'tests.xml', '<testsuites><testsuite><testcase status="run" /><testcase status="run"><failure /></testcase><testcase status="run"><skipped /></testcase></testsuite></testsuites>')
    env = dict(os.environ, EXPECTED_SHA=sha, MATRIX_JSON=json.dumps({'include':[{'variant':n} for n in names]}), GITHUB_STEP_SUMMARY=str(root/'summary.md'))
    comparison = root / 'COMPARISON.md'
    invoke('-File', helper, '-Mode', 'Comparison', '-Results', results, '-Output', comparison, env=env)
    report = comparison.read_text(encoding='utf8')
    assert '1 / 1 / 1' in report and 'missing or mismatched result' in report
    assert '| rwdi-nolto | BM_Example, ns | 4 | 2.16025 | 12 | 6.48074 |' in report, report
    assert 'informational only, different CPUs' in report
    assert 'CPU delta %' not in report and 'Real delta %' not in report
    assert '| rel-nolto | yes | yes | 100 | 100 |' in report, report
    assert '| rwdi-lto | yes | no | — | — |' in report, report
    assert '| rel-nolto | BM_Example, ns | 8 | 4.32049 | 24 | 12.9615 |' in report, report
    assert '| rwdi-lto | BM_Example, ns | 4 | 2.16025 | 12 | 6.48074 |' in report, report
    assert report == (root/'summary.md').read_text(encoding='utf8')
    env['MATRIX_JSON'] = json.dumps({'include':[{'variant':'rel-nolto'}]})
    invoke('-File', helper, '-Mode', 'Comparison', '-Results', results, '-Output', comparison, env=env)
    report = comparison.read_text(encoding='utf8')
    assert '| rel-nolto | BM_Example, ns | 8 | 4.32049 | 24 | 12.9615 |' in report
    assert 'No control result is available' in report
    print('Comparison fixtures passed. Conan revisions, option changes, size deltas, missing control, benchmark statistics and test counts checked.')

    mock = root / 'flags.ps1'
    write(mock, r'''param($helper, $lto)
function ninja {
    '"C:/LLVM/bin/clang-cl.exe" /MD /D_MT /Foobj/twitch-eventsub-ws.dir/session.cpp.obj -c C:/source/lib/session.cpp'
    'C:/LLVM/clang-cl.exe @compile.rsp /c C:/source/src/messages/layouts/MessageLayout.cpp'
    'C:/LLVM/clang-cl.exe @compile.rsp /c C:/source/src/widgets/helper/ChannelView.cpp'
    'C:/LLVM/clang-cl.exe @compile.rsp /c C:/source/src/main.cpp'
    'cmd.exe /C "C:\LLVM\lld-link.exe /out:bin\satorino.exe @link.rsp && cd ."'
}
& $helper -Mode Flags -Results . -Variant fixture -Lto $lto
''')
    write(root / 'compile.rsp', '/MD /O2 /Ob2 /Z7 -flto=thin')
    write(root / 'link.rsp', '/OPT:REF,ICF /DEBUG')
    invoke('-File', mock, helper, 'ON', cwd=root)
    assert 'LTO evidence: PASS' in (root/'FLAGS-fixture.md').read_text(encoding='utf8')
    assert '/OPT:REF,ICF' in (root/'FLAGS-fixture.md').read_text(encoding='utf8')
    invoke('-File', mock, helper, 'OFF', cwd=root, expected=1)
    write(root / 'compile.rsp', '/MD /O2 /Ob2 /Z7 -flto=thin -fno-lto')
    invoke('-File', mock, helper, 'ON', cwd=root, expected=1)
    invoke('-File', mock, helper, 'OFF', cwd=root)
    assert 'CRT: /MD' in (root/'FLAGS-fixture.md').read_text(encoding='utf8')
    crt_evidence = root / 'CRT-satorino.txt'
    assert 'twitch-eventsub-ws.dir/session.cpp.obj' in crt_evidence.read_text(encoding='utf8')
    for invalid in ['/MT', '-MTd', '/MD /MT', '/MDd', '']:
        write(root / 'compile.rsp', f'{invalid} /O2')
        result = invoke('-File', mock, helper, 'OFF', cwd=root, expected=1)
        assert 'CRT verification failed' in result
        assert 'CRT: FAIL' in crt_evidence.read_text(encoding='utf8')
    print('Flag fixtures passed. Response files, LTO, library evidence and CRT acceptance and rejection checked.')

    fixtures = root / 'zip-fixtures'
    fixtures.mkdir()
    payload = {'satorino/satorino.exe': b'Not an executable', 'satorino/modes': 'portable\r\n'}
    for name in names:
        archive(fixtures / f'satorino-{name}-portable-1234567.zip', payload)
    response = invoke('-File', kit, '-ZipFolder', fixtures, '-DryRun')
    assert 'without extraction or launch' in response
    assert len(list(fixtures.iterdir())) == 4
    package = fixtures / 'satorino-rel-lto-portable-1234567.zip'
    mixed = root / 'mixed-zip-fixtures'
    mixed.mkdir()
    for name in names:
        suffix = '7654321' if name == 'rel-lto' else '1234567'
        archive(mixed / f'satorino-{name}-portable-{suffix}.zip', payload)
    response = invoke('-File', kit, '-ZipFolder', mixed, '-DryRun', expected=1)
    assert 'same source SHA suffix' in response
    archive(package, payload | {'satorino/../../outside.txt': 'reject'})
    response = invoke('-File', kit, '-ZipFolder', fixtures, '-DryRun', expected=1)
    assert 'Unexpected archive layout' in response
    print('Measurement dry run passed, including mixed SHA and path traversal rejection. No app launch.')

    benchmark_folder = root / 'benchmark-bundles'
    benchmark_folder.mkdir()
    for name in ('rel-nolto', 'rel-lto'):
        bundle = benchmark_folder / f'perf-bench-{name}-{sha[:7]}'
        (bundle / 'platforms').mkdir(parents=True)
        for package_file in ('chatterino-benchmark.exe', 'Qt6Core.dll', 'platforms/qminimal.dll'):
            write(bundle / package_file, 'Fixture without executable code')
        write(bundle / 'BUILD-INFO.txt', f'Git SHA: {sha}\nVariant: {name}\n')
    response = invoke('-File', kit, '-BenchmarkFolder', benchmark_folder, '-DryRun')
    assert 'Skipping benchmarks for rwdi-nolto' in response
    assert 'Skipping benchmarks for rwdi-lto' in response
    assert 'Benchmark round 1: rel-nolto, rel-lto' in response
    assert 'Benchmark round 2: rel-lto, rel-nolto' in response
    assert 'Benchmark round 3: rel-nolto, rel-lto' in response
    assert 'without extraction or launch' in response
    write(bundle / 'BUILD-INFO.txt', f'Git SHA: {sha}\nVariant: rwdi-lto\n')
    response = invoke('-File', kit, '-BenchmarkFolder', benchmark_folder, '-DryRun', expected=1)
    assert 'Build information does not match bundle name' in response
    print('Benchmark dry-run fixtures passed. Missing variants and mismatched bundle metadata checked.')
