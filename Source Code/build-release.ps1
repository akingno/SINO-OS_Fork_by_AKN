param([string]$OutputDirectory,[string]$BuildId,[switch]$ShellBridge,[switch]$DebugLog,[switch]$SerialLog,[switch]$RamOnly,[switch]$ProbeReadOnly,[switch]$HpWorkspace,[switch]$Remote)
if ($Remote -and !$HpWorkspace) { throw "Remote requires -HpWorkspace" }
$ErrorActionPreference = 'Stop'
if(-not $OutputDirectory){
    $parent=Split-Path -Parent $PSScriptRoot
    $publicRuntime=Join-Path $parent 'Compiled Runtime'
    $OutputDirectory=if(Test-Path -LiteralPath $publicRuntime){$publicRuntime}else{$parent}
}
New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
& (Join-Path $PSScriptRoot 'build.ps1') -OutputDirectory $OutputDirectory -BuildId $BuildId -ShellBridge:$ShellBridge -DebugLog:$DebugLog -SerialLog:$SerialLog -RamOnly:$RamOnly -ProbeReadOnly:$ProbeReadOnly -HpWorkspace:$HpWorkspace -Remote:$Remote
if ($LASTEXITCODE -ne 0) { throw 'System build failed.' }

if ($RamOnly -or $ProbeReadOnly -or $HpWorkspace) { return }
foreach ($name in @('launch.ps1','check-data.ps1','new-data.ps1','Start PAVONIS.cmd','Getting Started.txt')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot ('release\'+$name)) -Destination (Join-Path $OutputDirectory $name) -Force
}
