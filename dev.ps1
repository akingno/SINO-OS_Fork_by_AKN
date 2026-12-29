param([switch]$BuildOnly,[switch]$VerifyOnly,[switch]$DebugLog,[switch]$SerialLog,[switch]$RamOnly,[switch]$ProbeReadOnly,[switch]$HpWorkspace,[switch]$Remote)
if ($Remote -and !$HpWorkspace) { throw "Remote requires -HpWorkspace" }
if ($HpWorkspace -and (!$BuildOnly -or !$SerialLog -or $RamOnly -or $ProbeReadOnly)) { throw 'Use -HpWorkspace with -BuildOnly -SerialLog only.' }
if ($ProbeReadOnly -and (!$BuildOnly -or !$SerialLog -or $RamOnly)) { throw 'Use -ProbeReadOnly with -BuildOnly -SerialLog only.' }
if ($RamOnly -and !$BuildOnly) { throw 'Use -RamOnly with -BuildOnly.' }
if ($VerifyOnly -and ($DebugLog -or $SerialLog)) { throw "Diagnostic logging requires a development build." }
$ErrorActionPreference = 'Stop'
if ($BuildOnly -and $VerifyOnly) { throw 'Choose either BuildOnly or VerifyOnly.' }
if ($VerifyOnly) {
    # The process suite verifies Ring 3 without a GUI frontend or keyboard input.
    & (Join-Path $PSScriptRoot 'regression.ps1') -Suite process
    exit $LASTEXITCODE
}
$devRoot = Join-Path $PSScriptRoot 'Build Output\dev'
New-Item -ItemType Directory -Path $devRoot -Force | Out-Null
$buildLock = $null
try {
    $buildLock = [IO.File]::Open((Join-Path $devRoot 'build.lock'),[IO.FileMode]::OpenOrCreate,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
    $helper = Join-Path $PSScriptRoot 'Source Code\tools\dev-run.js'
    if (-not $BuildOnly) {
        & node $helper check
        if ($LASTEXITCODE -ne 0) { throw 'Close the previous development VM before launching another.' }
    }
    $prefix = if ($HpWorkspace) { 'hp-' } elseif ($ProbeReadOnly) { 'probe-' } elseif ($RamOnly) { 'ram-' } else { 'dev-' }
    $buildId = $prefix + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss') + '-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
    $runRoot = Join-Path $devRoot ('runs\' + $buildId)
    & node $helper prepare $runRoot $buildId $DebugLog.IsPresent $SerialLog.IsPresent $RamOnly.IsPresent $ProbeReadOnly.IsPresent $HpWorkspace.IsPresent
    if ($LASTEXITCODE -ne 0) { throw 'Build preparation failed.' }
    & (Join-Path $PSScriptRoot 'Source Code\build-release.ps1') -OutputDirectory $runRoot -BuildId $buildId -DebugLog:$DebugLog -SerialLog:$SerialLog -RamOnly:$RamOnly -ProbeReadOnly:$ProbeReadOnly -HpWorkspace:$HpWorkspace -Remote:$Remote
    if ($LASTEXITCODE -ne 0) { throw 'Build failed. No VM was started.' }
    if ($BuildOnly) {
        & node $helper record $runRoot
        if ($LASTEXITCODE -eq 0) {
            Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Source Code\build32\kernel-normal.exe') -Destination (Join-Path $runRoot 'kernel-normal.exe')
        }
    } else {
        & node $helper run $runRoot
    }
    if ($LASTEXITCODE -ne 0) { throw 'Development build or boot verification failed. See the run directory above.' }
} finally {
    if ($buildLock) { $buildLock.Dispose() }
}
