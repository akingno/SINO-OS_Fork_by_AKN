param([string]$OutputDirectory,[switch]$TestImage,[string]$BuildId,[switch]$ShellBridge,[switch]$DebugLog,[switch]$SerialLog,[switch]$RamOnly,[switch]$ProbeReadOnly,[switch]$HpWorkspace,[switch]$Remote)
if ($Remote -and !$HpWorkspace) { throw "Remote requires -HpWorkspace" }
$ErrorActionPreference = 'Stop'
if ($BuildId -and $BuildId -notmatch '^[A-Za-z0-9._-]{1,64}$') { throw 'BuildId must contain 1-64 ASCII letters, digits, dots, underscores or hyphens.' }
if ($SerialLog -and $ShellBridge) { throw 'COM1 is reserved by ShellBridge.' }
if ($RamOnly -and ($TestImage -or $ShellBridge -or !$OutputDirectory -or $BuildId -notlike 'ram-*')) { throw 'RamOnly requires a dedicated ram-* development build.' }
if ($ProbeReadOnly -and ($RamOnly -or !$SerialLog -or $TestImage -or $ShellBridge -or !$OutputDirectory -or $BuildId -notlike 'probe-*')) { throw 'Invalid probe build' }
if ($HpWorkspace -and ($RamOnly -or $ProbeReadOnly -or !$SerialLog -or $TestImage -or $ShellBridge -or !$OutputDirectory -or $BuildId -notlike 'hp-*')) { throw 'Invalid HP workspace build' }
$taskRoot = $PSScriptRoot
# Keep an existing workspace selection and read-only setting across the rename.
$ext2Readonly = if ($env:PAVONIS_EXT2_READONLY) { $env:PAVONIS_EXT2_READONLY } else { $env:SINO_EXT2_READONLY }
$ext2Id = if ($env:PAVONIS_EXT2_UUID) { $env:PAVONIS_EXT2_UUID } else { $env:SINO_EXT2_UUID }
$ext2Uuid = ($ext2Id -replace '-', '').ToLowerInvariant()
if ($HpWorkspace) {
    if ($ext2Readonly -eq '1' -or $ext2Uuid) { throw 'HP requires its dedicated data UUID and writable configuration.' }
    $ext2Uuid='36801d74b8454b93a92f39c96308216a'
}
if ($ext2Uuid -and ($ext2Uuid -notmatch '^[0-9a-f]{32}$' -or $ext2Uuid -eq ('0' * 32))) { throw 'PAVONIS_EXT2_UUID must be a nonzero UUID.' }
$nasmPath = Join-Path $taskRoot 'tools\nasm-3.02\nasm.exe'
$toolRoot = $env:PAVONIS_TOOLCHAIN
if (-not $toolRoot) {
    $gccCommand = Get-Command gcc -ErrorAction SilentlyContinue
    if ($gccCommand) { $toolRoot = Split-Path -Parent $gccCommand.Source }
    elseif (Test-Path -LiteralPath 'Z:\LunaMakerDebug\w64devkit\bin\gcc.exe') { $toolRoot = 'Z:\LunaMakerDebug\w64devkit\bin' }
    else { throw 'Set PAVONIS_TOOLCHAIN to the bin folder of w64devkit / MinGW GCC with 32-bit code generation.' }
}
$gcc = Join-Path $toolRoot 'g++.exe'
$ld = Join-Path $toolRoot 'ld.exe'
$objcopy = Join-Path $toolRoot 'objcopy.exe'
$env:PAVONIS_TOOLCHAIN = $toolRoot
$buildPath = Join-Path $taskRoot 'build32'
if (!$OutputDirectory) { $OutputDirectory = $buildPath }
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
$filename = if ($HpWorkspace) { 'PAVONIS-hp.img' } elseif ($ProbeReadOnly) { 'PAVONIS-probe.img' } elseif ($RamOnly) { 'PAVONIS-ram.img' } else { 'PAVONIS.img' }
$target = Join-Path $OutputDirectory $filename
if (Test-Path -LiteralPath $target -PathType Leaf) { Remove-Item -LiteralPath $target }
New-Item -ItemType Directory -Path $buildPath -Force | Out-Null
if ($BuildId) {
    Set-Content -LiteralPath (Join-Path $buildPath 'build-id.h') -Encoding ASCII -Value ('#define PAVONIS_BUILD_ID "' + $BuildId + '"')
}
$sourcePath = Join-Path $taskRoot 'src32'
$bootDefines = @(Get-Content (Join-Path $sourcePath 'boot-layout.h') | ForEach-Object { if ($_ -match '^#define (BOOT_\w+) (\d+)$') { '-D' + $Matches[1] + '=' + $Matches[2] } })
$debugDefine = @(('-DPAVONIS_REMOTE=' + [int]$Remote.IsPresent),('-DPAVONIS_DEBUG_LOG=' + [int]$DebugLog.IsPresent), ('-DPAVONIS_SERIAL_LOG=' + [int]$SerialLog.IsPresent), ('-DPAVONIS_RAM_ONLY=' + [int]($RamOnly -or $ProbeReadOnly -or $HpWorkspace)), ('-DPAVONIS_HP=' + [int]$HpWorkspace.IsPresent), ('-DPAVONIS_PROBE=' + [int]$ProbeReadOnly.IsPresent))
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
$variants = @('normal')
if ($TestImage) { $variants += 'test' }
$kernelSources = @('kernel','lib/kstring','panic','fs/block_device','fs/memory_device','fs/ext2/ext2','fs/ext2/write','fs/ext2/write_runtime','fs/ext2/write_reclaim','fs/ext2/write_metadata','fs/ext2/write_file','fs/ext2/write_directory','fs/ext2/mount','fs/ext2/startup','mm/page','mm/page_cache','mm/slab','mm/kmalloc','mm/vma','mm/address_space','mm/range','mm/test_fault','mm/paging','mm/kmap','mm/uaccess','klog','serial_log','rtc','keyboard','object','task/process','task/thread','task/wait','task/memory','task/reclaim','task/kernel_stack','task/kernel_wait','task/scheduler','task/entry','sync/irq','sync/mutex','filesys','pipe','terminal','run_bridge','net','console','vfs/mount','vfs/node','vfs/path','vfs/observation','vfs/io','vfs/cached_read','vfs/authority','vfs/request','vfs/open_file','vfs/reclaim','vfs/directory','vfs/abi','vfs/volume','shell_bridge','disk')
foreach ($variant in $variants) {
    # The kernel owns its mapped stack; Windows stack-guard probing is inapplicable.
    # Emit per-function stack reports beside objects for entry-stack audits.
    $stackFlags = @('-fstack-usage','-fcallgraph-info=su','-Wframe-larger-than=1024')
    $cflags = @('-m32','-march=i386','-std=c++17','-Os','-ffreestanding','-fno-builtin','-fno-exceptions','-fno-rtti','-fno-threadsafe-statics','-fno-pic','-fno-pie','-fno-stack-protector','-fno-asynchronous-unwind-tables','-mno-stack-arg-probe','-mno-sse','-mno-mmx','-msoft-float','-mpreferred-stack-boundary=2','-mincoming-stack-boundary=2','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-Wno-register','-Wno-missing-field-initializers')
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
    $kernelObjects = @()
    $kernelGraphs = @()
    foreach ($source in $kernelSources) {
        $object = ($source -replace '/', '-')
        $objectPath = Join-Path $buildPath "$object-$variant.o"
        & $gcc @cflags @stackFlags -c (Join-Path $sourcePath "$source.cpp") -o $objectPath
        if ($LASTEXITCODE -ne 0) { throw "C compilation failed: $source ($variant)" }
        $kernelObjects += $objectPath
        $kernelGraphs += Join-Path $buildPath "$object-$variant.ci"
    }
    if ($RamOnly) { $kernelGraphs = @('--ram-only') + $kernelGraphs }
    & node (Join-Path $taskRoot 'tools/check-kernel-stack.js') @kernelGraphs
    if ($LASTEXITCODE -ne 0) { throw "Kernel stack budget check failed ($variant, ShellBridge=$ShellBridge)" }
    & $ld -m i386pe --image-base 0x10000 --file-alignment 0x200 --section-alignment 0x1000 --disable-reloc-section --disable-dynamicbase --no-insert-timestamp -T (Join-Path $sourcePath 'linker.ld') (Join-Path $buildPath 'entry.o') @kernelObjects -Map (Join-Path $buildPath "kernel-$variant.map") -o (Join-Path $buildPath "kernel-$variant.exe")
    if ($LASTEXITCODE -ne 0) { throw '32-bit kernel link failed' }
    & $objcopy -O binary (Join-Path $buildPath "kernel-$variant.exe") (Join-Path $buildPath "kernel-$variant.bin")
    if ($LASTEXITCODE -ne 0) { throw 'Flat kernel extraction failed' }
    & node (Join-Path $taskRoot 'build-image32.js') $variant $ShellBridge.IsPresent $OutputDirectory $DebugLog.IsPresent $SerialLog.IsPresent $RamOnly.IsPresent $ProbeReadOnly.IsPresent $HpWorkspace.IsPresent $Remote.IsPresent
    if ($LASTEXITCODE -ne 0) { throw '32-bit hard disk image creation failed' }
}
