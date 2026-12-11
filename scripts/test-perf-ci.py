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
assert unsets == ['benchmark_build']
assert 'test_build' not in steps and 'tests' not in steps
benchmark_build = steps['benchmark_build']['run']
configure = next(line.split('|', 1)[0].split() for line in benchmark_build.splitlines()
                 if line.lstrip().startswith('cmake '))
assert configure[:4] == ['cmake', '-DBUILD_TESTS=ON', '-DBUILD_BENCHMARKS=ON', '.']
ninja_commands = [line.split('|', 1)[0].split() for line in benchmark_build.splitlines()
                  if line.lstrip().startswith('ninja ')]
assert ninja_commands == [
    ['ninja', '-t', 'targets', 'all'],
    ['ninja', '-n', '-d', 'explain', 'chatterino-benchmark', '2>&1'],
    ['ninja', '-d', 'keeprsp', 'chatterino-benchmark', '2>&1'],
]
assert 'chatterino-test' not in benchmark_build
assert 'chatterino-test' not in wf_path.read_text(encoding='utf8')
diagnostic = next(step for step in wf['jobs']['build']['steps'] if step['name'] == 'Diagnose benchmark crash')
assert "matrix.variant == 'rwdi-nolto'" in diagnostic['if']
assert "steps.benchmark.outcome == 'failure'" in diagnostic['if']
assert steps['benchmark']['continue-on-error'] == 'true'
assert '-Evidence $env:EVIDENCE' in diagnostic['run']
build_steps = wf['jobs']['build']['steps']
upload = next(step for step in build_steps if step['name'] == 'Upload variant evidence even when checks fail')
assert build_steps.index(diagnostic) < build_steps.index(upload)
assert upload['if'] == 'always()'
assert upload['with']['path'].splitlines() == ['evidence/', '!evidence/*.zip']
benchmark_filter = '-BM_(ParseRecentMessages|BuildRecentMessages|FilterMessages).*'
assert wf['env']['BENCHMARK_FILTER'] == benchmark_filter
assert '--benchmark_filter=$env:BENCHMARK_FILTER' in steps['benchmark']['run']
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
    write(blocks / 'diagnose.ps1', (repo / 'scripts/diagnose-perf-benchmark.ps1').read_text(encoding='utf8'))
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
    print(f'YAML and {pscount} step scripts plus three PowerShell files parsed.')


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
            'result.json': {'sha':sha, 'variant':name, 'flags':'success', 'smoke':'success', 'benchmark':'success', 'package':'success'},
            'runner.json': {'cpu': f'Example CPU {name}', 'compiler': 'clang version 22', 'qt': '6.12.0'},
            'sizes.json': {'exe_bytes': 20 * multiple, 'zip_bytes': 40 * multiple, 'dlls': 36, 'pdb_bytes': 4096 if name == 'rwdi-nolto' else None},
            'conan-graph.json': {'graph': {'nodes': fixture_map}},
            f'benchmark-{name}.json': {'benchmarks': [
               dict(run_name='BM_Example', time_unit='ns', run_type='iteration', cpu_time=i*multiple, real_time=i*multiple*3)
               for i in range(1, 8)
            ] + [dict(run_name='BM_Example', time_unit='ns', run_type='aggregate', cpu_time=99, real_time=0)]},
        }.items():
            write(d / file, json.dumps(data))

    env = dict(os.environ, EXPECTED_SHA=sha, MATRIX_JSON=json.dumps({'include':[{'variant':n} for n in names]}), GITHUB_STEP_SUMMARY=str(root/'summary.md'))
    comparison = root / 'COMPARISON.md'
    invoke('-File', helper, '-Mode', 'Comparison', '-Results', results, '-Output', comparison, env=env)
    report = comparison.read_text(encoding='utf8')
    assert 'missing or mismatched result' in report
    assert 'Tests pass' not in report and 'Test build' not in report
    assert '| 20 | 40 | 36 | 4096 |' in report, report
    assert '| 40 | 80 | 36 | n/a (no debug info) |' in report, report
    status_table = report.split('## Package comparability', 1)[0]
    assert all(line.count('|') == 15 for line in status_table.splitlines() if line.startswith('|'))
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
    write(results / f'perf-variant-rel-nolto-{sha[:7]}' / 'benchmark-rel-nolto.json', '{"benchmarks":[')
    invoke('-File', helper, '-Mode', 'Comparison', '-Results', results, '-Output', comparison, env=env)
    assert 'has invalid benchmark JSON' in comparison.read_text(encoding='utf8')
    print('Comparison fixtures passed. Conan parity, size deltas, PDB display, benchmark statistics and malformed evidence checked.')

    package_script = steps['package']['run']
    size_start = package_script.index('  $archive = [IO.Compression.ZipFile]')
    sizes_script = root / 'sizes.ps1'
    write(sizes_script, 'param($zip)\n$ErrorActionPreference = "Stop"\n' + package_script[size_start:package_script.index('} finally {\n  "seconds=', size_start)])
    size_evidence = root / 'sizes-evidence'
    size_evidence.mkdir()
    for config, pdb_bytes in (('Release', None), ('RelWithDebInfo', 12)):
        build = root / config
        (build / 'bin').mkdir(parents=True)
        (build / 'satorino').mkdir()
        write(build / 'satorino/satorino.exe', 'fixture')
        if pdb_bytes is not None:
            (build / 'bin/satorino.pdb').write_bytes(b'.' * pdb_bytes)
        zip_path = build / 'archive.zip'
        archive(zip_path, {'satorino/a.dll': '', 'satorino/plugins/b.DLL': '', 'satorino/modes': 'portable'})
        invoke('-File', sizes_script, zip_path, cwd=build, env=dict(os.environ, EVIDENCE=str(size_evidence)))
        sizes = json.loads((size_evidence / 'sizes.json').read_text(encoding='utf8'))
        assert sizes['dlls'] == 2 and sizes['pdb_bytes'] == pdb_bytes, sizes
    print('Size fixtures passed. Both configs count DLLs from the ZIP and report an absent PDB as null.')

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
    assert f'Benchmark filter: {benchmark_filter}' in response
    response_override = invoke('-File', kit, '-BenchmarkFolder', benchmark_folder, '-BenchmarkFilter', 'BM_LinkParsing', '-DryRun')
    assert 'Benchmark filter: BM_LinkParsing' in response_override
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

    json_test = root / 'read-benchmark-json.ps1'
    write(json_test, r"""param($kit, $path, [int] $code)
$ErrorActionPreference = 'Stop'
$ast = [System.Management.Automation.Language.Parser]::ParseFile($kit, [ref]$null, [ref]$null)
$reader = $ast.Find({
    param($node)
    $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Read-BenchmarkIterations'
}, $false)
. ([scriptblock]::Create($reader.Extent.Text))
@(Read-BenchmarkIterations $path $code 2).Count
""")
    valid = root / 'complete-benchmark.json'
    iteration = dict(run_name='BM_LinkParsing', time_unit='ns', run_type='iteration', cpu_time=1, real_time=2)
    write(valid, json.dumps({'benchmarks': [iteration, iteration]}))
    assert 'WARNING' not in invoke('-File', json_test, kit, valid, 0)
    response = invoke('-File', json_test, kit, valid, 8)
    assert 'Using complete JSON' in response and response.rstrip().endswith('2')
    for name, body, reason in [
        ('truncated-benchmark.json', '{"benchmarks":[', 'invalid or truncated'),
        ('empty-benchmark.json', '', 'no successful iterations'),
        ('incomplete-benchmark.json', json.dumps({'benchmarks': [iteration]}), '1/2 iterations'),
    ]:
        broken = root / name
        write(broken, body)
        response = invoke('-File', json_test, kit, broken, 8, expected=1)
        assert name in response and reason in response, response
    print('Benchmark JSON fixtures passed. Complete nonzero results warn, and bad files name the path.')
