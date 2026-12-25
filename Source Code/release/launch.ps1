param([switch]$HeadlessTest, [ValidateRange(1024,65535)][int]$QmpPort = 4585)
# Standalone release profile; kept in sync with tools/vm-config.js.
$memoryMiB = 4096
$cpuCount = 1
$ErrorActionPreference = 'Stop'
try {
    $packageRoot = $PSScriptRoot
    # The public bundle contains SINO binaries, not a redistributed QEMU build.
    $candidates=@()
    if($env:SINO_QEMU_DIR){$candidates+=$env:SINO_QEMU_DIR}
    $candidates+=Join-Path $packageRoot 'QEMU'
    $candidates+=Join-Path $env:ProgramFiles 'qemu'
    # Reuse the user's existing development installation when kept beside this release.
    $candidates+=Join-Path (Split-Path -Parent (Split-Path -Parent $packageRoot)) 'sino\QEMU'
    foreach($name in @('qemu-system-i386w.exe','qemu-system-i386.exe')){
        $found=Get-Command $name -ErrorAction SilentlyContinue
        if($found){$candidates+=Split-Path -Parent $found.Source}
    }
    $qemuExe=$null
    foreach($folder in $candidates){
        foreach($name in @('qemu-system-i386w.exe','qemu-system-i386.exe')){
            $candidate=Join-Path $folder $name
            if(Test-Path -LiteralPath $candidate){$qemuExe=[IO.Path]::GetFullPath($candidate);break}
        }
        if($qemuExe){break}
    }
    if(-not $qemuExe){throw 'Please install QEMU for Windows: https://www.qemu.org/download/#windows . Or set SINO_QEMU_DIR to its directory. See the Documentation folder.'}
    $qemuRoot=Split-Path -Parent $qemuExe
    $oldQemuExe=Join-Path $qemuRoot 'qemu-system-i386.exe'
    $qemuShare=Join-Path $qemuRoot 'share'
    if(Test-Path -LiteralPath (Join-Path $qemuShare 'qemu\bios-256k.bin')){$qemuShare=Join-Path $qemuShare 'qemu'}
    $iso = Join-Path $packageRoot 'SINO.iso'
    $baseData = Join-Path $packageRoot 'Data'
    $port=$QmpPort
    $vmName='SINO Desktop'
    $dataRoot=$baseData
    if (-not (Test-Path -LiteralPath $qemuExe)) { throw 'QEMU is missing. Keep the QEMU folder beside this launcher.' }
    if (-not (Test-Path -LiteralPath $iso)) { throw 'SINO.iso is missing. Keep the ISO beside this launcher.' }
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class SinoWindow {
    public delegate bool EnumProc(IntPtr window, IntPtr value);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc callback, IntPtr value);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr window, StringBuilder name, int count);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr window, StringBuilder text, int count);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr window);
    [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr window, int command);
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr window);
    public static IntPtr FindDisplay(uint pid) {
        IntPtr primary=IntPtr.Zero, visible=IntPtr.Zero, fallback=IntPtr.Zero;
        EnumWindows(delegate(IntPtr window, IntPtr value) {
            uint owner; GetWindowThreadProcessId(window,out owner);
            if(owner!=pid) return true;
            var name=new StringBuilder(256); GetClassName(window,name,name.Capacity);
            string kind=name.ToString();
            if(kind!="SDL_app"&&kind!="gdkWindowToplevel") return true;
            var title=new StringBuilder(512); GetWindowText(window,title,title.Capacity);
            if(title.ToString().Contains("-0)")||(kind=="gdkWindowToplevel"&&title.ToString().Contains("SINO"))) primary=window;
            if(IsWindowVisible(window)) visible=window;
            if(fallback==IntPtr.Zero) fallback=window;
            return true;
        },IntPtr.Zero);
        return primary!=IntPtr.Zero?primary:visible!=IntPtr.Zero?visible:fallback;
    }
    public static bool Reveal(IntPtr window) {
        if(window==IntPtr.Zero) return false;
        if(IsIconic(window)) ShowWindow(window,9);
        ShowWindow(window,5);
        SetForegroundWindow(window);
        return IsWindowVisible(window)&&!IsIconic(window);
    }
}
'@
    function Show-SinoDisplay($process) {
        $deadline = [DateTime]::UtcNow.AddSeconds(20)
        do {
            $process.Refresh()
            if ($process.HasExited) { throw 'QEMU exited before its display opened. See Data\startup.log.' }
            $window = [SinoWindow]::FindDisplay([uint32]$process.Id)
            $bootLog = Join-Path $dataRoot 'kernel.log'
            $ready = (Test-Path -LiteralPath $bootLog) -and (Select-String -LiteralPath $bootLog -Pattern 'CONSOLE SHELL ready' -Quiet)
            if ($ready -and $window -ne [IntPtr]::Zero -and [SinoWindow]::Reveal($window)) {
                # Recheck after the display has settled at the desktop's mode.
                Start-Sleep -Milliseconds 250
                $window = [SinoWindow]::FindDisplay([uint32]$process.Id)
                if (-not [SinoWindow]::Reveal($window)) { continue }
                $line = '{0:u} PID={1} HWND={2} visible=True minimized=False' -f [DateTime]::UtcNow,$process.Id,$window.ToInt64()
                Add-Content -LiteralPath (Join-Path $dataRoot 'launcher.log') -Value $line
                Write-Output 'The SINO Desktop window is open.'
                return
            }
            Start-Sleep -Milliseconds 100
        } while ([DateTime]::UtcNow -lt $deadline)
        throw 'QEMU is running, but its desktop window could not be shown. See Data\startup.log.'
    }
    $active = Get-CimInstance Win32_Process -Filter "Name = 'qemu-system-i386.exe'" |
        Where-Object { $_.ExecutablePath -eq $oldQemuExe -and $_.CommandLine -match ('127\.0\.0\.1:'+$port) } | Select-Object -First 1
    if (-not $active) {
        $active = Get-CimInstance Win32_Process -Filter "Name = 'qemu-system-i386w.exe'" |
            Where-Object { $_.ExecutablePath -eq $qemuExe -and $_.CommandLine -match ('127\.0\.0\.1:'+$port) } | Select-Object -First 1
    }
    if ($active) {
        $existing = Get-Process -Id $active.ProcessId
        # MainWindowHandle excludes hidden windows. Enumerate owned GUI windows.
        if($HeadlessTest){throw "QMP port already belongs to a running VM"}
        Show-SinoDisplay $existing
        exit 0
    }
    New-Item -ItemType Directory -Path $dataRoot -Force | Out-Null
    $dataDisk = Join-Path $dataRoot 'data-ext2.img'
    if (-not (Test-Path -LiteralPath $dataDisk)) {
        $template = Join-Path $packageRoot 'empty-data.ext2'
        if (-not (Test-Path -LiteralPath $template)) { throw 'Missing empty-data.ext2 template; existing data.img is preserved.' }
        [IO.File]::Copy($template,$dataDisk,$false)
    }
    $dataBytes = (Get-Item -LiteralPath $dataDisk).Length
    if ($dataBytes -le 0 -or $dataBytes % 512 -ne 0 -or $dataBytes -gt 137438953472) { throw 'Data image exceeds sector/LBA28 bounds.' }
    & (Join-Path $PSScriptRoot 'check-data.ps1') -Image $dataDisk -ReportDirectory (Join-Path $dataRoot 'disk-check') -Distro $(if($env:SINO_WSL_DISTRO){$env:SINO_WSL_DISTRO}else{'Debian'})
    # Standalone release has no Node dependency. Record the same explicit mapping
    # as the development/shared VM helper; this is attachment evidence, not UUID.
    $isoPath = Join-Path $packageRoot 'SINO.iso'
    $volumeMap = @(
        @{file=[IO.Path]::GetFullPath($dataDisk);ideIndex=0;readonly=$false;purpose='data';bytes=$dataBytes;id='sino-volume-0'},
        @{file=[IO.Path]::GetFullPath($isoPath);ideIndex=2;readonly=$true;purpose='boot';bytes=(Get-Item -LiteralPath $isoPath).Length;id='sino-volume-2'}
    )
    $volumeMap | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $dataRoot 'volume-map.json') -Encoding UTF8
    # QEMU receives ASCII relative paths, so spaces in the release path remain safe.
    $dataUri=New-Object Uri ([IO.Path]::GetFullPath($dataRoot)+'\')
    $shareUri=New-Object Uri ([IO.Path]::GetFullPath($qemuShare)+'\')
    $sharePath=if($dataUri.Scheme-eq $shareUri.Scheme-and $dataUri.Host-eq $shareUri.Host-and $dataUri.Segments[1]-eq $shareUri.Segments[1]){[Uri]::UnescapeDataString($dataUri.MakeRelativeUri($shareUri).ToString())}else{$qemuShare}
    $arguments = @('-L',('"'+$sharePath+'"'),'-name',('"'+$vmName+'"'),
        '-machine','pc,vmport=on','-accel','tcg','-smp',([string]$cpuCount),'-m',($memoryMiB.ToString()+'M'),'-vga','std','-nic','none',
        '-drive','file=data-ext2.img,format=raw,if=ide,index=0,id=sino-volume-0',
        '-drive','file=../SINO.iso,format=raw,media=cdrom,if=ide,index=2,id=sino-volume-2,readonly=on')
    $arguments+=@('-boot','order=d','-rtc','base=localtime','-display',$(if($HeadlessTest){'none'}else{'gtk,show-menubar=off,show-cursor=off,zoom-to-fit=off'}),
        '-debugcon','file:kernel.log','-global','isa-debugcon.iobase=0xe9',
        '-qmp',('tcp:127.0.0.1:'+$port+',server=on,wait=off'))
    # The official GUI executable needs no console. Hidden also hides its display.
    $process = Start-Process -FilePath $qemuExe -ArgumentList $arguments -WorkingDirectory $dataRoot `
        -WindowStyle $(if($HeadlessTest){'Hidden'}else{'Normal'}) -RedirectStandardError (Join-Path $dataRoot 'startup.log') -PassThru
    if($HeadlessTest){$process.Id | Set-Content -LiteralPath (Join-Path $dataRoot 'test-process.pid')}else{Show-SinoDisplay $process}
} catch {
    if($HeadlessTest){[Console]::Error.WriteLine($_.Exception.Message);exit 1}
    Add-Type -AssemblyName System.Windows.Forms
    [System.Windows.Forms.MessageBox]::Show($_.Exception.Message,'SINO - Startup failed') | Out-Null
    exit 1
}
