[CmdletBinding(DefaultParameterSetName='Live')]
param(
    [Parameter(Mandatory=$true)][string]$BuildDirectory,
    [Parameter(ParameterSetName='Live')][ValidatePattern('^COM[1-9][0-9]*$')][string]$Port='COM3',
    [Parameter(ParameterSetName='Live')][ValidateRange(1,4000000)][int]$Baud=115200,
    [Parameter(ParameterSetName='Live')][switch]$Reconnect,
    [Parameter(Mandatory=$true,ParameterSetName='Replay')][string]$Replay,
    [string]$RunDirectory
)
$ErrorActionPreference='Stop'
$outputRoot = & node (Join-Path $PSScriptRoot 'Source Code\tools\output.js') init
if ($LASTEXITCODE) { throw 'Cannot initialize build output.' }
$BuildDirectory = (Resolve-Path -LiteralPath $BuildDirectory).Path
if ((Split-Path -Parent $BuildDirectory) -eq (Join-Path $outputRoot 'archive')) {
    & node (Join-Path $PSScriptRoot 'Source Code\tools\archive-build.js') verify (Split-Path -Leaf $BuildDirectory)
    if ($LASTEXITCODE) { throw 'Capture archive verification failed.' }
}
$tool=Join-Path $PSScriptRoot 'Source Code\tools\hardware\capture.js'
if (!$RunDirectory) {
    $RunDirectory=Join-Path $outputRoot ('hardware\'+[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss')+'-'+[Guid]::NewGuid().ToString('N').Substring(0,8))
}
$RunDirectory=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($RunDirectory)
& node $tool prepare $BuildDirectory $RunDirectory
if ($LASTEXITCODE) { throw 'Capture preparation failed.' }
Write-Host "Capture: $RunDirectory"
if (!$Replay -and (Get-Content -LiteralPath (Join-Path $BuildDirectory 'build.json') -Raw | ConvertFrom-Json).remote) {
    if ($Baud -ne 115200) { throw 'Remote requires 115200 baud' }
    & node (Join-Path $PSScriptRoot 'Source Code\tools\hardware\collector.js') $RunDirectory $Port $Reconnect.IsPresent
    if ($LASTEXITCODE) { throw 'Remote collector stopped' }
    return
}
$clock=[Diagnostics.Stopwatch]::StartNew()
$offset=0L
$inputStream=$null
$raw=$null
$events=$null
function Write-CaptureEvent([string]$Kind,[int]$Count=0) {
    $eventData=@{kind=$Kind;ms=$clock.ElapsedMilliseconds;offset=$offset;bytes=$Count}
    if ($Kind -eq 'connect') { $eventData.port=$Port; $eventData.baud=$Baud }
    $events.WriteLine(($eventData | ConvertTo-Json -Compress))
}
try {
    $raw=[IO.File]::Open((Join-Path $RunDirectory 'serial.bin'),'CreateNew','Write','Read')
    $events=[IO.StreamWriter]::new((Join-Path $RunDirectory 'events.jsonl'),$false,[Text.UTF8Encoding]::new($false))
    $events.AutoFlush=$true
    $buf=[byte[]]::new(4096)
    if ($Replay) {
        $inputStream=[IO.File]::OpenRead((Resolve-Path -LiteralPath $Replay).Path)
        Write-CaptureEvent 'replay'
    } else {
        $inputStream=[IO.Ports.SerialPort]::new($Port,$Baud,'None',8,'One')
        $inputStream.Handshake='None'
        $inputStream.ReadTimeout=250
        $inputStream.ReadBufferSize=65536
    }
    $connected=$false
    $retry=$false
    while ($true) {
        if (!$Replay -and !$connected) {
            try { $inputStream.Open() }
            catch {
                if ($retry) { Start-Sleep -Milliseconds 500; continue }
                $cause=$_.Exception.GetBaseException()
                $reason=if ($cause -is [UnauthorizedAccessException]) { 'busy or access denied' }
                    elseif ($cause -is [ArgumentException]) { 'invalid settings' }
                    elseif ([IO.Ports.SerialPort]::GetPortNames() -notcontains $Port) { 'port missing' }
                    else { 'driver or device error' }
                throw "Cannot open $Port at $Baud ($reason): $($cause.Message)"
            }
            $connected=$true
            Write-CaptureEvent 'connect'
            Write-Host "Listening on $Port at $Baud 8N1. Ctrl+C stops capture."
        }
        try {
            $n=$inputStream.Read($buf,0,$buf.Length)
            if (!$Replay -and !$n) { throw "Unexpected end of serial stream on $Port" }
        } catch [TimeoutException] { continue }
        catch {
            if ($Replay) { throw }
            Write-CaptureEvent 'disconnect'
            if (!$Reconnect) { throw }
            Write-Warning "Disconnected from $Port. Waiting for reconnect."
            $connected=$false
            try { $inputStream.Close() } catch { Write-Warning $_.Exception.Message }
            $retry=$true
            continue
        }
        if (!$n) { break }
        $raw.Write($buf,0,$n)
        $raw.Flush()
        Write-CaptureEvent 'data' $n
        $offset+=$n
        if (!$Replay) {
            [Console]::Write(([Text.Encoding]::ASCII.GetString($buf,0,$n) -replace '[^\x20-\x7E\r\n\t]','?'))
        }
    }
} finally {
    try { if ($inputStream) { $inputStream.Dispose() } }
    finally {
        try { if ($raw) { $raw.Dispose() } }
        finally { if ($events) { $events.Dispose() } }
    }
    if ($events -and $raw) {
        & node $tool analyze $RunDirectory
        if ($LASTEXITCODE) { throw "Capture analysis failed. Raw bytes: $RunDirectory" }
    }
}
