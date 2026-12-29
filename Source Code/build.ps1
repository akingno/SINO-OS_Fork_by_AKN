param([string]$OutputDirectory,[switch]$TestImage,[string]$BuildId,[switch]$ShellBridge,[switch]$DebugLog,[switch]$SerialLog,[switch]$RamOnly,[switch]$ProbeReadOnly,[switch]$HpWorkspace,[switch]$Remote)
if ($Remote -and !$HpWorkspace) { throw "Remote requires -HpWorkspace" }
$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'build32.ps1') -OutputDirectory $OutputDirectory -TestImage:$TestImage -BuildId $BuildId -ShellBridge:$ShellBridge -DebugLog:$DebugLog -SerialLog:$SerialLog -RamOnly:$RamOnly -ProbeReadOnly:$ProbeReadOnly -HpWorkspace:$HpWorkspace -Remote:$Remote
