# SPDX-FileCopyrightText: 2026 The Satorino authors
#
# SPDX-License-Identifier: MIT

[CmdletBinding()]
param(
    [Parameter(Mandatory)] [ValidateSet('Flags', 'Crt', 'Comparison')] [string] $Mode,
    [Parameter(Mandatory)] [string] $Results,
    [string] $Variant,
    [ValidateSet('ON', 'OFF')] [string] $Lto,
    [string] $Target = 'bin/satorino.exe',
    [string] $Output
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$invariant = [Globalization.CultureInfo]::InvariantCulture

function Expand-ResponseFile([string] $Command) {
    [regex]::Replace($Command, '@(?:"([^"]+)"|([^\s"]+))', {
        param($match)
        $path = if ($match.Groups[1].Success) { $match.Groups[1].Value } else { $match.Groups[2].Value }
        if (Test-Path -LiteralPath $path -PathType Leaf) {
            return (Get-Content -LiteralPath $path -Raw).Trim()
        }
        return $match.Value
    })
}

function Get-Flags([string] $Command, [string] $Pattern) {
    $flags = @([regex]::Matches($Command, "(?i)(?<!\S)(?:$Pattern)(?=\s|$)") |
            ForEach-Object Value | Select-Object -Unique)
    if ($flags.Count) { return $flags -join ', ' }
    return 'none explicit'
}

function Get-CrtEvidence([string[]] $Commands) {
    $compiles = @(
        foreach ($command in $Commands) {
            if ($command -notmatch '(?i)(?:^|[\\/"\s])clang-cl(?:\.exe)?(?=["\s])') { continue }
            $line = Expand-ResponseFile $command
            if ($line -match '(?i)(?:^|\s)"?[/\-]c"?(?=\s|$)') { $line }
        }
    )
    $wrong = @($compiles | Where-Object {
        $_ -match '(?i)(?:^|\s)"?[/\-]M(?:Td?|Dd)"?(?=\s|$)' -or
        $_ -notmatch '(?i)(?:^|\s)"?[/\-]MD"?(?=\s|$)'
    })
    $library = $compiles | Where-Object { $_ -match '(?i)twitch-eventsub-ws\.dir[\\/]' } | Select-Object -First 1
    @{
        success = $compiles.Count -gt 0 -and $wrong.Count -eq 0 -and $null -ne $library
        count = $compiles.Count
        library = $library
        violations = $wrong
    }
}

if ($Mode -in 'Flags', 'Crt') {
    $commands = @(ninja -t commands $Target)
    $crt = Get-CrtEvidence $commands
    $crtSummary = if ($crt.success) { 'CRT: /MD' } else { 'CRT: FAIL (expected /MD)' }
    $crtEvidence = @(
        $crtSummary
        "clang-cl compile commands checked: $($crt.count)"
        'twitch-eventsub-ws library compile command:'
        $crt.library
        if ($crt.violations.Count) {
            'Commands using a different CRT or missing /MD:'
            $crt.violations
        }
    )
    $crtEvidence | Set-Content -LiteralPath (Join-Path $Results "CRT-$([IO.Path]::GetFileNameWithoutExtension($Target)).txt")
    Write-Host "$Target — $crtSummary ($($crt.count) compile commands)"
    if ($crt.library) { Write-Host $crt.library }
    if ($Mode -eq 'Crt') {
        if (!$crt.success) { throw "CRT verification failed for $Variant ($Target)." }
        return
    }
    $commandsPath = Join-Path $Results "COMMANDS-$Variant.txt"
    $flagsPath = Join-Path $Results "FLAGS-$Variant.md"
    $commands | Set-Content -LiteralPath $commandsPath
    $compilers = [ordered]@{}
    foreach ($file in 'MessageLayout.cpp', 'ChannelView.cpp', 'main.cpp') {
        $pattern = if ($file -eq 'main.cpp') {
            '[\\/]src[\\/]main\.cpp(?:"|\s|$)'
        } else {
            "[\\/]" + [regex]::Escape($file) + '(?:"|\s|$)'
        }
        $line = $commands | Where-Object { $_ -match $pattern -and $_ -match '(?i)clang-cl(?:\.exe)?(?:"|\s)' } |
            Select-Object -Last 1
        if ($line) { $compilers[$file] = Expand-ResponseFile $line }
    }
    $link = $commands | Where-Object { $_ -match '(?i)lld-link(?:\.exe)?(?:"|\s)' -and $_ -match '(?i)bin[\\/]satorino\.exe\b' } |
        Select-Object -Last 1
    $link = if ($link) { Expand-ResponseFile $link } else { '' }
    $ltoFlag = '(?i)(?<!\S)(?:-flto(?:=[^ \t"]+)?|/GL\+?)(?=\s|$)'
    $compileSwitch = "$ltoFlag|(?i)(?<!\S)(?:-fno-lto|/GL-)(?=\s|$)"
    $flags = @(
        "# Effective flags — $Variant"
        ''
        "Requested IPO: $Lto. These are explicit switches from Ninja commands. Compiler and linker defaults are not reported as observed flags."
        ''
        $crtSummary
        ''
    )
    foreach ($file in $compilers.Keys) {
        $line = $compilers[$file]
        $flags += @(
            "### $file"
            ''
            "- Optimisation: $(Get-Flags $line '[/\-](?:O[0123sdxt]|Oi[-+]?|Gy[-+]?|Gw[-+]?|DNDEBUG)')"
            "- Inlining: $(Get-Flags $line '[/\-]Ob[0-3]|-f(?:no-)?inline(?:-functions)?')"
            "- LTO: $(Get-Flags $line '/GL[-+]?|-f(?:no-)?lto(?:=\S+)?')"
            "- Debug: $(Get-Flags $line '/Z[7iI]|-g(?:\S*)?')"
            ''
        )
    }
    $flags += @(
        '### Executable link'
        ''
        "- Linker switches: $(Get-Flags $link '[/\-](?:OPT:[^\s"]+|LTCG(?::[^\s"]+)?|DEBUG(?::[^\s"]+)?|INCREMENTAL(?::[^\s"]+)?|PDB:[^\s"]+|lldltocache:[^\s"]+)|-flto(?:=\S+)?')"
        '- Direct LLD can consume LLVM bitcode without an explicit LTCG switch.'
    )
    $found = $compilers.Count -eq 3 -and $link.Length -gt 0
    $expected = $Lto -eq 'ON'
    $allMatch = @($compilers.Values | Where-Object {
        $switches = [regex]::Matches($_, $compileSwitch)
        $enabled = $switches.Count -gt 0 -and $switches[$switches.Count - 1].Value -match $ltoFlag
        $enabled -ne $expected
    }).Count -eq 0
    $linkEnablesLto = $link -match "$ltoFlag|(?i)(?<!\S)/LTCG(?::(?!OFF\b)\S+)?(?=\s|$)"
    $linkDisablesLto = $link -match '(?i)(?<!\S)(?:-fno-lto|/LTCG:OFF)(?=\s|$)'
    $verified = $found -and $allMatch -and
        (($expected -and !$linkDisablesLto) -or (!$expected -and !$linkEnablesLto))
    $flags += @('', "LTO evidence: $(if ($verified) { 'PASS' } else { 'FAIL' })")
    $flags | Set-Content -LiteralPath $flagsPath
    Add-Content -LiteralPath (Join-Path $Results 'BUILD-INFO.txt') "LTO command verification: $(if ($verified) { $Lto } else { 'FAILED' })"
    @($compilers.Keys | ForEach-Object { '', "Compile: $_", $compilers[$_] }) + @('', 'Executable link', $link) |
        Add-Content -LiteralPath $commandsPath
    if (!$crt.success) { throw "CRT verification failed for $Variant ($Target). See CRT-satorino.txt." }
    if (!$verified) { throw "Missing commands or inconsistent LTO switches for $Variant. See FLAGS-$Variant.md." }
    return
}

function Read-Json([string] $Path) {
    if (Test-Path -LiteralPath $Path -PathType Leaf) {
        return (Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json -AsHashtable)
    }
    return @{}
}

function Format-Cell($Value) {
    if ($null -eq $Value -or "$Value" -eq '') { return '—' }
    return "$Value".Replace('|', '\|').Replace("`r",' ').Replace("`n",' ')
}

function Format-Number([double] $Value) {
    $Value.ToString('G6', $invariant)
}

function Add-Row($Cells) {
    $report.Add('| ' + (($Cells | ForEach-Object { Format-Cell $_ }) -join ' | ') + ' | ')
}

function Get-TestCounts([string] $Path) {
    if (!(Test-Path -LiteralPath $Path -PathType Leaf)) { return '—' }
    [xml]$xml = Get-Content -LiteralPath $Path -Raw
    $counts = @{ pass = 0; fail = 0; skip = 0 }
    foreach ($test in $xml.SelectNodes('/testsuites/testsuite/testcase')) {
        if ($test.SelectSingleNode('failure|error')) { $counts.fail++ }
        elseif ($test.GetAttribute('status') -ne 'run' -or $test.SelectSingleNode('skipped')) { $counts.skip++ }
        else { $counts.pass++ }
    }
    "$($counts.pass) / $($counts.fail) / $($counts.skip)"
}

function Get-Stats([double[]] $Values) {
    $sorted = @($Values | Sort-Object)
    $mid = [int][Math]::Floor($sorted.Length / 2)
    $median = if ($sorted.Length % 2) { $sorted[$mid] } else { ($sorted[$mid - 1] + $sorted[$mid]) / 2 }
    $mean = ($Values | Measure-Object -Average).Average
    $sumSquares = ($Values | ForEach-Object { ($_ - $mean) * ($_ - $mean) } | Measure-Object -Sum).Sum
    @{ median = $median; sd = [Math]::Sqrt($sumSquares / ($Values.Length - 1)) }
}

function Get-DependencyIdentity($Graph) {
    if (!$Graph.graph.nodes) { return '' }
    $identities = foreach ($node in $Graph.graph.nodes.Values) {
        if (!$node.ref -or !$node.package_id -or $node.context -ne 'host') { continue }
        $identity = [ordered]@{
            package = ($node.ref -split '[@#]', 2)[0]
            package_id = $node.package_id
        }
        foreach ($field in 'options', 'settings') {
            $identity[$field] = [ordered]@{}
            foreach ($key in ($node[$field].Keys | Sort-Object -CaseSensitive)) {
                $identity[$field][$key] = $node[$field][$key]
            }
        }
        $identity | ConvertTo-Json -Depth 6 -Compress
    }
    ($identities | Sort-Object -CaseSensitive) -join "`n"
}

function Get-SizeDelta($Size, $ControlSize) {
    if ($Size -gt 0 -and $ControlSize -gt 0) {
        Format-Number (100 * ($Size / $ControlSize - 1))
    }
}

$report = [Collections.Generic.List[string]]::new()
$report.Add('# Satorino Windows performance comparison')
$report.Add('')
$report.Add("Pinned source: $env:EXPECTED_SHA")
$report.Add('')
$report.Add('GitHub runner timings are indicative. VM hardware, placement and background load can differ. Use paired trials on one Windows PC for release decisions.')
$report.Add('')
Add-Row @('Variant', 'CPU', 'Runner image', 'EXE bytes', 'ZIP bytes', 'DLLs', 'PDB bytes', 'Configure s', 'Build s', 'Package s', 'Tests pass / fail / skip', 'Test build / run', 'Flags', 'Smoke', 'Benchmark build / run', 'Package')
Add-Row (@('---') * 16)

$artifacts = @{}
$baselineName = 'rwdi-nolto'
$matrix = ($env:MATRIX_JSON | ConvertFrom-Json -AsHashtable).include
foreach ($entry in $matrix) {
    $name = $entry.variant
    $dir = Join-Path $Results "perf-variant-$name-$($env:EXPECTED_SHA.Substring(0, 7))"
    $result = Read-Json (Join-Path $dir 'result.json')
    $runner = Read-Json (Join-Path $dir 'runner.json')
    $sizes = Read-Json (Join-Path $dir 'sizes.json')
    if ($result.sha -cne $env:EXPECTED_SHA -or $result.variant -cne $name) {
        Add-Row (@($name, 'missing or mismatched result') + (@('—') * 14))
        continue
    }
    Add-Row @(
        $name; $runner.cpu; $runner.runner; $sizes.exe_bytes; $sizes.zip_bytes; $sizes.dlls; $sizes.pdb_bytes
        $result.configure_seconds; $result.build_seconds; $result.package_seconds
        (Get-TestCounts (Join-Path $dir 'tests.xml'))
        "$($result.test_build) / $($result.tests)"
        $result.flags; $result.smoke; "$($result.benchmark_build) / $($result.benchmark)"; $result.package
    )
    $artifacts[$name] = @{
        dir = $dir; runner = $runner; result = $result; sizes = $sizes
        packageIdentity = Get-DependencyIdentity (Read-Json (Join-Path $dir 'conan-graph.json'))
    }
}

$report.Add('')
$report.Add('## Package comparability')
$report.Add('')
$control = $artifacts[$baselineName]
if (!$control) {
    $report.Add('No control result is available for dependency or toolchain comparison.')
} else {
    Add-Row @('Variant', 'Same compiler and Qt as control', 'Same Conan host packages as control', 'EXE size delta %', 'ZIP size delta %')
    Add-Row (@('---') * 5)
    foreach ($name in $matrix.variant) {
        if (!$artifacts.ContainsKey($name)) { continue }
        $current = $artifacts[$name]
        $toolchain = if (!$current.runner.compiler -or !$control.runner.compiler) { 'unknown' }
            elseif ($current.runner.compiler -ceq $control.runner.compiler -and $current.runner.qt -ceq $control.runner.qt) { 'yes' } else { 'no' }
        $packages = if (!$current.packageIdentity -or !$control.packageIdentity) { 'unknown' }
            elseif ($current.packageIdentity -ceq $control.packageIdentity) { 'yes' } else { 'no' }
        $exeDelta = $null
        $zipDelta = $null
        if ($packages -eq 'yes' -and $toolchain -eq 'yes' -and
            $current.result.package -eq 'success' -and $control.result.package -eq 'success' -and
            $current.result.flags -eq 'success' -and $control.result.flags -eq 'success') {
            $exeDelta = Get-SizeDelta $current.sizes.exe_bytes $control.sizes.exe_bytes
            $zipDelta = Get-SizeDelta $current.sizes.zip_bytes $control.sizes.zip_bytes
        }
        Add-Row @($name, $toolchain, $packages, $exeDelta, $zipDelta)
    }
}
$report.Add('')
$report.Add('## CI benchmarks (informational only, different CPUs)')
$report.Add('')
$report.Add('Each statistic uses seven raw iterations. SD is sample standard deviation. Run the perf-bench bundles back to back on one Windows PC for timing deltas.')
$report.Add('')
$stats = @{}
foreach ($name in $matrix.variant) {
    if (!$artifacts.ContainsKey($name)) { continue }
    $artifact = $artifacts[$name]
    if ($artifact.result.benchmark -ne 'success') {
        $errorPath = Join-Path $artifact.dir 'benchmark-error.txt'
        $message = if (Test-Path -LiteralPath $errorPath) {
            Get-Content -LiteralPath $errorPath | Select-Object -First 1
        } else { 'No successful run. See the variant step and logs.' }
        $report.Add("- $name benchmark unavailable. $message")
        continue
    }
    $bench = Read-Json (Join-Path $artifact.dir "benchmark-$name.json")
    $stats[$name] = @{}
    if (!$bench.benchmarks) { $report.Add("- $name has no benchmark JSON rows.") }
    foreach ($group in ($bench.benchmarks | Group-Object run_name, time_unit)) {
        $iterations = @($group.Group | Where-Object { $_.run_type -eq 'iteration' -and !$_.error_occurred -and $null -ne $_.cpu_time -and $null -ne $_.real_time })
        if ($iterations.Count -ne 7) {
            $report.Add("- $name $($group.Name) has $($iterations.Count)/7 valid iterations.")
            continue
        }
        $stats[$name][$group.Name] = @{
            cpu = Get-Stats $iterations.cpu_time
            real = Get-Stats $iterations.real_time
        }
    }
}

$report.Add('')
Add-Row @('Variant', 'Benchmark and unit', 'CPU median', 'CPU SD', 'Real median', 'Real SD')
Add-Row (@('---') * 6)
foreach ($name in $matrix.variant) {
    if (!$stats.ContainsKey($name)) { continue }
    foreach ($key in ($stats[$name].Keys | Sort-Object)) {
        $value = $stats[$name][$key]
        Add-Row @($name, $key, (Format-Number $value.cpu.median), (Format-Number $value.cpu.sd),
            (Format-Number $value.real.median), (Format-Number $value.real.sd))
    }
}
$report | Set-Content -LiteralPath $Output -Encoding utf8
if ($env:GITHUB_STEP_SUMMARY) { $report | Add-Content -LiteralPath $env:GITHUB_STEP_SUMMARY -Encoding utf8 }
