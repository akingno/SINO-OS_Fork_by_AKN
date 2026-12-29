param([string]$OutputDirectory,[switch]$TestImage,[string]$BuildId,[switch]$ShellBridge,[switch]$DebugLog)
$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'build32.ps1') -OutputDirectory $OutputDirectory -TestImage:$TestImage -BuildId $BuildId -ShellBridge:$ShellBridge -DebugLog:$DebugLog
