param([string]$OutputDirectory,[string]$BuildId,[switch]$ShellBridge)
$ErrorActionPreference = 'Stop'
if(-not $OutputDirectory){
    $parent=Split-Path -Parent $PSScriptRoot
    $publicRuntime=Join-Path $parent 'Compiled Runtime'
    $OutputDirectory=if(Test-Path -LiteralPath $publicRuntime){$publicRuntime}else{$parent}
}
New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
& (Join-Path $PSScriptRoot 'build.ps1') -BuildId $BuildId -ShellBridge:$ShellBridge
if ($LASTEXITCODE -ne 0) { throw 'System build failed.' }
& node (Join-Path $PSScriptRoot 'build-iso.js') (Join-Path $PSScriptRoot 'sino.img') (Join-Path $OutputDirectory 'SINO.iso')
if ($LASTEXITCODE -ne 0) { throw 'ISO build failed.' }

foreach ($name in @('launch.ps1','check-data.ps1','new-data.ps1','Start SINO.cmd','Getting Started.txt')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot ('release\'+$name)) -Destination (Join-Path $OutputDirectory $name) -Force
}
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'build32\empty-data.ext2') -Destination (Join-Path $OutputDirectory 'empty-data.ext2') -Force
