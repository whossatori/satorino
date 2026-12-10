# SPDX-FileCopyrightText: 2026 The Satorino authors
#
# SPDX-License-Identifier: MIT

[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Evidence,
    [Parameter(Mandatory)] [string] $SymbolDirectory
)

$ErrorActionPreference = 'Stop'
$bundle = (Get-Location).ProviderPath
$log = Join-Path $Evidence 'benchmark-crash-probes.txt'
$exeName = 'chatterino-benchmark.exe'
$exe = Join-Path $bundle $exeName
$scratch = (New-Item -ItemType Directory -Path (Join-Path $env:RUNNER_TEMP "perf-bench-crash-$([guid]::NewGuid())")).FullName
# Discover tools before isolating the child DLL search path.
$debugger = foreach ($name in 'cdb.exe', 'windbg.exe', 'WinDbgX.exe') {
    $command = Get-Command $name -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    $sdkPath = Join-Path ${env:ProgramFiles(x86)} "Windows Kits/10/Debuggers/x64/$name"
    if (Test-Path -LiteralPath $sdkPath -PathType Leaf) { $sdkPath; break }
    if ($command) { $command.Source; break }
}

$env:Path = "$env:SystemRoot/System32;$env:SystemRoot"
$env:QT_PLUGIN_PATH = $bundle
$env:QT_QPA_PLATFORM_PLUGIN_PATH = Join-Path $bundle 'platforms'
$env:QT_QPA_PLATFORM = 'minimal'
$env:APPDATA = $scratch
$env:LOCALAPPDATA = $scratch
$env:TEMP = $scratch
$env:TMP = $scratch

function Write-Evidence([string] $Line) {
    Write-Host $Line
    Add-Content -LiteralPath $log -Value $Line
}

function Invoke-Probe([string] $Program, [string[]] $Arguments, [int] $TimeoutSeconds = 45) {
    $start = [Diagnostics.ProcessStartInfo]::new($Program)
    $start.WorkingDirectory = $bundle
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    foreach ($argument in $Arguments) { $start.ArgumentList.Add($argument) }

    $process = [Diagnostics.Process]::Start($start)
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        if (!$process.WaitForExit($TimeoutSeconds * 1000)) {
            $process.Kill($true)
            $null = $process.WaitForExit(5000)
            return @{ TimedOut = $true }
        }
        @{
            ExitCode = $process.ExitCode
            Stdout = $stdout.GetAwaiter().GetResult()
            Stderr = $stderr.GetAwaiter().GetResult()
        }
    } finally { $process.Dispose() }
}

function Get-BenchmarkArguments([string] $Case) {
    "--benchmark_filter=^$Case(/|$)"
    '--benchmark_min_time=1x'
    '--benchmark_color=false'
}

$crashCase = $null
$exception = $null
foreach ($case in 'BM_ParseRecentMessages', 'BM_BuildRecentMessages', 'BM_FilterMessages', 'BM_LinkParsing') {
    $arguments = @(Get-BenchmarkArguments $case)
    $probe = Invoke-Probe $exe $arguments
    if ($probe.TimedOut) {
        Write-Evidence "$case timed out."
        continue
    }
    Write-Evidence ('{0} exit code {1} (0x{1:X8})' -f $case, $probe.ExitCode)
    foreach ($stream in 'Stdout', 'Stderr') {
        $last = ($probe[$stream] -split '\r?\n' | Where-Object { $_.Trim() } | Select-Object -Last 1)
        if (!$last) { $last = '(no output)' }
        Write-Evidence "  Last $stream line — $last"
    }
    if ($probe.ExitCode -lt 0 -and !$crashCase) {
        $crashCase = $case
        $exception = '0x{0:X8}' -f $probe.ExitCode
    }
}

if (!$debugger) { Write-Evidence 'CDB and WinDbg unavailable.' }
if (!$crashCase) {
    Write-Evidence 'No crash exit code reproduced in the individual probes.'
    return
}
$crashArgs = @(Get-BenchmarkArguments $crashCase)

if ($debugger) {
    $symbols = (Resolve-Path -LiteralPath $SymbolDirectory).ProviderPath
    $pdb = Join-Path $symbols 'chatterino-benchmark.pdb'
    if (!(Test-Path -LiteralPath $pdb -PathType Leaf)) { Write-Evidence "Benchmark PDB missing at $pdb." }
    $stack = Join-Path $Evidence 'crash-stack.txt'
    $commands = ('sxd -c2 "!analyze -v; k; q" {0}; g' -f $exception)
    Write-Evidence "Running $crashCase under $debugger with symbols from $symbols."
    $debug = Invoke-Probe $debugger (@('-G', '-y', $symbols, '-logo', $stack, '-c', $commands, $exe) + $crashArgs) 90
    if ($debug.TimedOut) { Write-Evidence 'Debugger timed out. Any captured output is in crash-stack.txt.' }
    if (!(Test-Path -LiteralPath $stack -PathType Leaf)) {
        Write-Evidence 'Debugger did not create crash-stack.txt.'
        @($debug.Stdout, $debug.Stderr) | Set-Content -LiteralPath $stack
    }
    return
}

Write-Evidence "Enabling per-executable Windows Error Reporting minidumps for $crashCase."
$dumpFolder = (New-Item -ItemType Directory -Path (Join-Path $scratch 'dumps')).FullName
$key = "SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps\$exeName"
$registry = [Microsoft.Win32.Registry]::LocalMachine.CreateSubKey($key)
$original = @{}
$properties = [ordered]@{
    DumpFolder = @{ Value = $dumpFolder; Kind = 'ExpandString' }
    DumpType = @{ Value = 1; Kind = 'DWord' }
    DumpCount = @{ Value = 1; Kind = 'DWord' }
}
try {
    foreach ($name in $properties.Keys) {
        $original[$name] = if ($name -in $registry.GetValueNames()) {
            @{
                Value = $registry.GetValue($name, $null, 'DoNotExpandEnvironmentNames')
                Kind = $registry.GetValueKind($name)
            }
        }
        $registry.SetValue($name, $properties[$name].Value, $properties[$name].Kind)
    }
    $null = Invoke-Probe $exe $crashArgs
    $dump = Get-ChildItem -LiteralPath $dumpFolder -File -Filter '*.dmp' | Select-Object -First 1
    if ($dump) { Write-Evidence "Minidump $($dump.FullName) ($($dump.Length) bytes)" }
    else { Write-Evidence 'Windows Error Reporting did not produce a minidump.' }
} finally {
    foreach ($name in $original.Keys) {
        if ($original[$name]) {
            $registry.SetValue($name, $original[$name].Value, $original[$name].Kind)
        } else {
            $registry.DeleteValue($name, $false)
        }
    }
    $registry.Dispose()
}