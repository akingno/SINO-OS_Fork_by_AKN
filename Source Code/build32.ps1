param([string]$OutputDirectory,[switch]$TestImage,[string]$BuildId,[switch]$ShellBridge,[switch]$DebugLog,[switch]$SerialLog,[switch]$RamOnly,[switch]$ProbeReadOnly,[switch]$HpWorkspace,[switch]$Remote)
if ($Remote -and !$HpWorkspace) { throw "Remote requires -HpWorkspace" }
$ErrorActionPreference = 'Stop'
if ($BuildId -and $BuildId -notmatch '^[A-Za-z0-9._-]{1,64}$') { throw 'BuildId must contain 1-64 ASCII letters, digits, dots, underscores or hyphens.' }
if ($SerialLog -and $ShellBridge) { throw 'COM1 is reserved by ShellBridge.' }
if ($RamOnly -and ($TestImage -or $ShellBridge -or !$OutputDirectory -or $BuildId -notlike 'ram-*')) { throw 'RamOnly requires a dedicated ram-* development build.' }
if ($ProbeReadOnly -and ($RamOnly -or !$SerialLog -or $TestImage -or $ShellBridge -or !$OutputDirectory -or $BuildId -notlike 'probe-*')) { throw 'Invalid probe build' }
if ($HpWorkspace -and ($RamOnly -or $ProbeReadOnly -or !$SerialLog -or $TestImage -or $ShellBridge -or !$OutputDirectory -or $BuildId -notlike 'hp-*')) { throw 'Invalid HP workspace build' }
$taskRoot = $PSScriptRoot
$ext2Readonly = $env:PAVONIS_EXT2_READONLY
$ext2Id = $env:PAVONIS_EXT2_UUID
$ext2Uuid = ($ext2Id -replace '-', '').ToLowerInvariant()
if ($HpWorkspace) {
    if ($ext2Readonly -eq '1' -or $ext2Uuid) { throw 'HP requires its dedicated data UUID and writable configuration.' }
    $ext2Uuid='36801d74b8454b93a92f39c96308216a'
}
if ($ext2Uuid -and ($ext2Uuid -notmatch '^[0-9a-f]{32}$' -or $ext2Uuid -eq ('0' * 32))) { throw 'PAVONIS_EXT2_UUID must be a nonzero UUID.' }
$nasmPath = Join-Path $taskRoot 'tools\nasm-3.02\nasm.exe'
$buildPath = Join-Path $taskRoot 'build32'
if (!$OutputDirectory) {
    $OutputDirectory = & node (Join-Path $taskRoot 'tools/output.js') run kernel
    if ($LASTEXITCODE -ne 0 -or !$OutputDirectory) { throw 'Cannot allocate kernel run' }
    Write-Host "Build directory: $OutputDirectory"
}
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
$filename = if ($HpWorkspace) { 'PAVONIS-hp.img' } elseif ($ProbeReadOnly) { 'PAVONIS-probe.img' } elseif ($RamOnly) { 'PAVONIS-ram.img' } else { 'PAVONIS.img' }
$target = Join-Path $OutputDirectory $filename
if ((Test-Path -LiteralPath $target -PathType Leaf)) { Remove-Item -LiteralPath $target }
New-Item -ItemType Directory -Path $buildPath -Force | Out-Null
if ($BuildId) {
    Set-Content -LiteralPath (Join-Path $buildPath 'build-id.h') -Encoding ASCII -Value ('#define PAVONIS_BUILD_ID "' + $BuildId + '"')
}
if ($Remote) {
    if (!$BuildId) { throw 'Remote requires a unique build identity' }
    $sealKey = New-Object byte[] 32
    $generator = [Security.Cryptography.RandomNumberGenerator]::Create()
    try { $generator.GetBytes($sealKey) } finally { $generator.Dispose() }
    Add-Content -LiteralPath (Join-Path $buildPath 'build-id.h') -Encoding ASCII -Value ('#define PAVONIS_CATALOG_KEY {' + ($sealKey -join ',') + '}')
}
$sourcePath = Join-Path $taskRoot 'src32'
$bootDefines = @(Get-Content (Join-Path $sourcePath 'boot-layout.h') | ForEach-Object { if ($_ -match '^#define (BOOT_\w+) (\d+)$') { '-D' + $Matches[1] + '=' + $Matches[2] } })
$debugDefine = @(('-DPAVONIS_REMOTE=' + [int]$Remote.IsPresent),('-DPAVONIS_DEBUG_LOG=' + [int]$DebugLog.IsPresent), ('-DPAVONIS_SERIAL_LOG=' + [int]$SerialLog.IsPresent), ('-DPAVONIS_RAM_ONLY=' + [int]($RamOnly -or $ProbeReadOnly -or $HpWorkspace)), ('-DPAVONIS_HP=' + [int]$HpWorkspace.IsPresent), ('-DPAVONIS_PROBE=' + [int]$ProbeReadOnly.IsPresent))
$productVersion = & node (Join-Path $taskRoot 'tools/product-version.js')
if ($LASTEXITCODE -ne 0) { throw 'Cannot read product version' }
$bootDefines += "-DPAVONIS_VERSION='$productVersion'"
$bootDefines += $debugDefine
$bootSources = @('boot','loader')
foreach ($source in $bootSources) {
    & $nasmPath @bootDefines -f bin -Wall -Werror -w-reloc-abs-word -w-reloc-abs-dword (Join-Path $sourcePath "$source.asm") -o (Join-Path $buildPath "$source.bin") -l (Join-Path $buildPath "$source.lst")
    if ($LASTEXITCODE -ne 0) { throw "Assembly failed: $source" }
}
# COFF relocations are resolved by the linker below.
& $nasmPath @debugDefine -f win32 -Wall -Werror -w-reloc-abs-dword -w-reloc-rel-dword (Join-Path $sourcePath 'entry.asm') -o (Join-Path $buildPath 'entry.o')
if ($LASTEXITCODE -ne 0) { throw '32-bit entry assembly failed' }
& node (Join-Path $taskRoot 'tools/build-user.js') $ShellBridge.IsPresent $Remote.IsPresent
if ($LASTEXITCODE -ne 0) { throw 'User application build failed' }
# Keep the input list, objects and reports together for this invocation.
$kernelDir = Join-Path $OutputDirectory ('kernel-' + [Guid]::NewGuid().ToString('N').Substring(0,8))
New-Item -ItemType Directory -Path $kernelDir | Out-Null
$versions = & node (Join-Path $taskRoot 'tools/host-tools.js')
if ($LASTEXITCODE -ne 0) { throw 'LLVM tool discovery failed' }
$versions += & $nasmPath --version
$versions | Set-Content -Encoding UTF8 -LiteralPath (Join-Path $kernelDir 'host-versions.txt')
$variants = @('normal')
if ($TestImage) { $variants += 'test' }
$kernelSources = @('kernel','lib/kstring','panic','fs/block_device','fs/memory_device','fs/ext2/ext2','fs/ext2/write','fs/ext2/write_runtime','fs/ext2/write_reclaim','fs/ext2/write_metadata','fs/ext2/write_file','fs/ext2/write_directory','fs/ext2/mount','fs/ext2/startup','mm/page','mm/page_cache','mm/slab','mm/kmalloc','mm/vma','mm/address_space','mm/range','mm/test_fault','mm/paging','mm/kmap','mm/uaccess','klog','serial_log','rtc','keyboard','object','task/process','task/thread','task/wait','task/memory','task/reclaim','task/kernel_stack','task/kernel_wait','task/scheduler','task/entry','sync/irq','sync/mutex','filesys','pipe','terminal','run_bridge','console','vfs/mount','vfs/installed','vfs/node','vfs/path','vfs/observation','vfs/io','vfs/cached_read','vfs/authority','vfs/request','vfs/open_file','vfs/reclaim','vfs/directory','vfs/abi','vfs/volume','shell_bridge','disk')
foreach ($variant in $variants) {
    # The kernel owns its mapped stack; Windows stack-guard probing is inapplicable.
    $cflags = @('-march=i386','-std=c++17','-Os','-ffreestanding','-fno-builtin','-fno-exceptions','-fno-rtti','-fno-threadsafe-statics','-fno-pic','-fno-pie','-fno-stack-protector','-fno-asynchronous-unwind-tables','-mno-stack-arg-probe','-mno-sse','-mno-mmx','-msoft-float','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-Wno-register','-Wno-missing-field-initializers')
    $cflags += $debugDefine
    if ($SerialLog) { $cflags += @('-g1','-fno-omit-frame-pointer','-fno-optimize-sibling-calls') }
    if ($ext2Uuid) {
        $uuidHeader = Join-Path $buildPath 'ext2-config.h'
        Set-Content -LiteralPath $uuidHeader -Encoding ASCII -Value ('#define PAVONIS_EXT2_UUID "' + $ext2Uuid + '"')
        $cflags += @('-include', $uuidHeader)
    }
    if ($variant -eq 'test') { $cflags += '-DSELFTEST=1' }
    if ($ShellBridge) { $cflags += '-DPAVONIS_SHELL_BRIDGE=1' }
    if ($ext2Readonly -eq '1') { $cflags += '-DPAVONIS_EXT2_READONLY=1' }
    if ($variant -eq 'test' -and $ShellBridge) { $cflags += '-DPAVONIS_KMAP_FORCE_SLOT=1' }
    if ($BuildId) { $cflags += @('-include',(Join-Path $buildPath 'build-id.h')) }
    $plan = Join-Path $kernelDir "inputs-$variant.json"
    @{ sources=$kernelSources; flags=$cflags } | ConvertTo-Json -Depth 4 | Set-Content -Encoding UTF8 -LiteralPath $plan
    $stem = "kernel-$variant"
    $objectDir = Join-Path $kernelDir $stem
    & node (Join-Path $taskRoot 'tools/kernel-clang.js') $plan $objectDir
    if ($LASTEXITCODE -ne 0) { throw "Clang compilation failed ($variant)" }
    & node (Join-Path $taskRoot 'tools/check-clang-stack.js') $plan $objectDir
    if ($LASTEXITCODE -ne 0) { throw "Kernel stack budget failed ($variant)" }
    & node (Join-Path $taskRoot 'tools/kernel-link.js') $objectDir $nasmPath (Join-Path $buildPath 'entry.o')
    if ($LASTEXITCODE -ne 0) { throw '32-bit kernel link failed' }
    & node (Join-Path $taskRoot 'tools/kernel-clang.js') --inspect $objectDir
    if ($LASTEXITCODE -ne 0) { throw "Kernel inspection failed ($variant)" }
    foreach ($suffix in 'exe','map','bin','layout.json') {
        Copy-Item -LiteralPath "$objectDir.$suffix" -Destination (Join-Path $buildPath "$stem.$suffix") -Force
    }
    & node (Join-Path $taskRoot 'build-image32.js') $variant $ShellBridge.IsPresent $OutputDirectory $DebugLog.IsPresent $SerialLog.IsPresent $RamOnly.IsPresent $ProbeReadOnly.IsPresent $HpWorkspace.IsPresent $Remote.IsPresent
    if ($LASTEXITCODE -ne 0) { throw '32-bit hard disk image creation failed' }
}
