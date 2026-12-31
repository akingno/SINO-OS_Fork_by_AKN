# Run against a live serial.ps1 capture. Only a trusted direct cable is supported.
[CmdletBinding(DefaultParameterSetName='Run')]
param(
 [Parameter(Mandatory=$true)][string]$RunDirectory,
 [Parameter(ParameterSetName='Run',Mandatory=$true)][string]$Command,
 [Parameter(ParameterSetName='Put',Mandatory=$true)][string]$Upload,
 [Parameter(ParameterSetName='Get',Mandatory=$true)][string]$Download,
 [Parameter(ParameterSetName='Put',Mandatory=$true)][Parameter(ParameterSetName='Get',Mandatory=$true)][string]$To,
 [Parameter(ParameterSetName='Put')][Parameter(ParameterSetName='Get')][switch]$Replace,
 [Parameter(ParameterSetName='Run')][switch]$Preview,
 [Parameter(ParameterSetName='Capabilities',Mandatory=$true)][switch]$Capabilities,
 [Parameter(ParameterSetName='Install',Mandatory=$true)][string]$Install,
 [Parameter(ParameterSetName='Inspect',Mandatory=$true)][string]$Inspect,
 [Parameter(ParameterSetName='Versions',Mandatory=$true)][string]$Versions,
 [Parameter(ParameterSetName='Select',Mandatory=$true)][string]$SelectApp,
 [Parameter(ParameterSetName='Select',Mandatory=$true)][uint32]$Revision,
 [Parameter(ParameterSetName='Remove',Mandatory=$true)][string]$Uninstall,
 [Parameter(ParameterSetName='Install')][switch]$Candidate,
 [Parameter(ParameterSetName='Install')][Parameter(ParameterSetName='Select',Mandatory=$true)][Parameter(ParameterSetName='Remove',Mandatory=$true)][uint32]$ExpectedGeneration=0,
 [Parameter(ParameterSetName='Install')][Parameter(ParameterSetName='Select')][Parameter(ParameterSetName='Remove')][string]$OperationId,
 [switch]$Json
)
$ErrorActionPreference='Stop'
if ($Preview) { return $Command }
$channel=(Get-Content -LiteralPath (Join-Path $RunDirectory 'manifest.json') -Raw | ConvertFrom-Json).channel
if ($channel -cnotmatch '^PAVONIS-[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12}\z') { throw 'Expected a live remote capture' }
$request=@{op='command';arg=$Command;replace=$Replace.IsPresent}
if ($Upload) { $request.op='put'; $request.arg=$To; $request.local=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Upload) }
if ($Download) { $request.op='get'; $request.arg=$Download; $request.local=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($To) }
if ($Capabilities) { $request.op='capabilities'; $request.arg='' }
if ($Inspect) { $request.op='inspect'; $request.arg=$Inspect }
if ($Versions) { $request.op='versions'; $request.arg=$Versions }
if ($Install -or $SelectApp -or $Uninstall) {
    if (!$OperationId) { $OperationId=[guid]::NewGuid().ToString('N') }
    $request.arg=$OperationId
    $request.expected=$ExpectedGeneration
    [Console]::Error.WriteLine("Operation $OperationId. Expected generation $ExpectedGeneration.")
}
if ($SelectApp) { $request.op='select'; $request.name=$SelectApp; $request.target=$Revision }
if ($Uninstall) { $request.op='uninstall'; $request.name=$Uninstall }
if ($Install) {
    $request.op='install'; $request.candidate=$Candidate.IsPresent
    $request.local=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Install)
    $artifact=(Get-Content -LiteralPath (Join-Path $request.local 'manifest.json') -Encoding UTF8 -Raw|ConvertFrom-Json).files[0]
    [Console]::Error.WriteLine("Install $($artifact.name)  SHA-256 $($artifact.sha256)")
}
$pipe=[IO.Pipes.NamedPipeClientStream]::new('.',$channel,[IO.Pipes.PipeDirection]::InOut,[IO.Pipes.PipeOptions]::Asynchronous,[Security.Principal.TokenImpersonationLevel]::Identification)
try {
    $pipe.Connect(2000)
    $data=[Text.Encoding]::ASCII.GetBytes([Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes(($request|ConvertTo-Json -Compress)))+[char]10)
    $pipe.Write($data,0,$data.Length)
    $reader=[IO.StreamReader]::new($pipe)
    do {
        $task=$reader.ReadLineAsync()
        if (!$task.Wait($(if ($Install) { -1 } else { 620000 })) -or !$task.Result) { throw 'Collector lost. Outcome unknown. Do not replay writes.' }
        if ($task.Result -eq '?') {
            [Console]::Error.WriteLine('Request ready. On HP press Ctrl+G, check name and SHA-256, then Ctrl+Y to approve. Esc rejects. Follow the installed build screen for other keys.')
        }
    } while ($task.Result -eq '?')
    $answer=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($task.Result))
    $r=$answer|ConvertFrom-Json
    if ($Json) { $answer }
    elseif ($r.error) {
        if ($r.stdout) { [Console]::Out.Write([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($r.stdout))) }
        if ($r.stderr) { [Console]::Error.Write([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($r.stderr))) }
        throw $answer
    }
    elseif ($Command) {
        [Console]::Out.Write([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($r.stdout)))
        [Console]::Error.Write([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($r.stderr)))
        if ($r.truncated) { Write-Warning 'Output truncated. See requests.jsonl.' }
    } else { $r }
    if ($r.error) { exit 1 }
    if ($Command) { exit $r.exit }
} finally { $pipe.Dispose() }
