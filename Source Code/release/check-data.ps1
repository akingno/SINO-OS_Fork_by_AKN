param([Parameter(Mandatory=$true)][string]$Image,
      [Parameter(Mandatory=$true)][string]$ReportDirectory,
      [string]$Distro='Debian')
$ErrorActionPreference='Stop'
$report=@{result='FAIL';image=[IO.Path]::GetFullPath($Image);environment="WSL $Distro /usr/sbin/e2fsck";volumes=@();attempted=$false}
New-Item -ItemType Directory -Force -Path $ReportDirectory | Out-Null
function Read-At([long]$offset,[int]$length) {
    $bytes=New-Object byte[] $length
    $stream=[IO.File]::Open($report.image,'Open','Read','None')
    try {if($offset -lt 0 -or $offset+$length -gt $stream.Length){throw 'Image range out of bounds'};$stream.Position=$offset;if($stream.Read($bytes,0,$length)-ne $length){throw 'Short image read'}}finally{$stream.Dispose()}
    return ,$bytes
}
function Quote-Bash([string]$text) { return "'"+$text.Replace("'","'"+'"'+"'"+'"'+"'")+"'" }
try {
    $item=Get-Item -LiteralPath $report.image
    if($item.PSIsContainer -or $item.Length -lt 2048 -or $item.Length%512){throw 'Expected a sector-aligned image file'}
    # Windows exclusive open rejects a QEMU/other open image, including clean fast path.
    $head=Read-At 0 2048
    $regions=@()
    if([BitConverter]::ToUInt16($head,1080)-eq 0xef53){$regions+=@{offset=0L;bytes=$item.Length}}
    elseif($head[510]-eq 0x55 -and $head[511]-eq 0xaa){
        for($i=0;$i-lt 4;$i++){
            $p=446+16*$i;$type=$head[$p+4];if(!$type){continue}
            if($type-in @(5,15,133,238)){throw 'GPT/extended partitions are unsupported; inspect the exact image manually'}
            $start=512L*[BitConverter]::ToUInt32($head,$p+8);$bytes=512L*[BitConverter]::ToUInt32($head,$p+12)
            if($start-lt 512 -or $bytes-lt 2048 -or $start+$bytes-gt $item.Length){throw 'Invalid MBR partition bounds'}
            foreach($other in $regions){if($start-lt $other.offset+$other.bytes -and $other.offset-lt $start+$bytes){throw 'Overlapping MBR partitions'}}
            $regions+=@{offset=$start;bytes=$bytes}
        }
    }
    foreach($region in $regions){
        $sb=Read-At ($region.offset+1024) 1024
        if([BitConverter]::ToUInt16($sb,56)-ne 0xef53){continue}
        $entry=@{offset=$region.offset;bytes=$region.bytes;beforeState=[BitConverter]::ToUInt16($sb,58);result='clean';exitCode=$null}
        $report.volumes+=,$entry
        if($entry.beforeState-eq 1){continue}
        $report.attempted=$true
        $folder=Quote-Bash ([IO.Path]::GetDirectoryName($report.image))
        $filename=Quote-Bash ([IO.Path]::GetFileName($report.image))
        $script=@'
set -eu
export LC_ALL=C
command -v /usr/sbin/e2fsck >/dev/null
host=$(mktemp -d /root/sino-check-XXXXXX)
loop=''
cleanup(){
 if [ -n "$loop" ]; then losetup -d "$loop" || return; fi
 for attempt in $(seq 1 50); do
   if ! mountpoint -q "$host"; then rmdir "$host"; return; fi
   if umount "$host" 2>/dev/null; then rmdir "$host"; return; fi
   sleep 0.1
 done
 echo "Temporary host mount still busy: $host" >&2; return 32
}
trap cleanup EXIT
mount -t drvfs __FOLDER__ "$host"
file="$host/"__FILE__
# Do not check an image already associated with a host loop device.
if [ -n "$(losetup -j "$file")" ]; then echo 'Image is already attached to a Linux loop device' >&2; exit 16; fi
loop=$(losetup --find --show --offset __OFFSET__ --sizelimit __BYTES__ "$file")
set +e
echo BEFORE_CHECK
/usr/sbin/e2fsck -fn "$loop"
echo "BEFORE_EXIT=$?"
echo REPAIR_CHECK
/usr/sbin/e2fsck -p "$loop"
code=$?
printf '\nCHECKER_EXIT=%s\n' "$code"
if [ "$code" = 0 ] || [ "$code" = 1 ]; then
  echo AFTER_CHECK
  after=$(/usr/sbin/e2fsck -fn "$loop" 2>&1)
  verified=$?
  printf '%s\n' "$after"
  echo "AFTER_EXIT=$verified"
  if [ "$verified" != 0 ] || printf '%s\n' "$after" | grep -Fq '? no'; then code=4; fi
fi
set -e
sync
exit "$code"
'@
        if($Image -match '[,;]'){throw 'WSL drvfs cannot check this image path containing comma or semicolon; move the package to another folder.'}
        $script=$script.Replace('__FOLDER__',$folder).Replace('__FILE__',$filename).Replace('__OFFSET__',[string]$region.offset).Replace('__BYTES__',[string]$region.bytes)
        $stem=Join-Path $ReportDirectory ('e2fsck-'+$region.offset)
        [IO.File]::WriteAllText($stem+'.sh',$script.Replace("`r`n","`n"),(New-Object Text.UTF8Encoding($false)))
        # stdin is UTF-8; native exit status is retained, never tested as a bit mask.
        $oldEncoding=$OutputEncoding;$OutputEncoding=[Text.UTF8Encoding]::new($false)
        try {$ErrorActionPreference='Continue';$output=($script.Replace("`r`n","`n")+"`n") | & wsl.exe -d $Distro -u root --cd /root -- bash -s 2>&1;$code=$LASTEXITCODE}finally{$OutputEncoding=$oldEncoding;$ErrorActionPreference='Stop'}
        $output | Out-File -LiteralPath ($stem+'.log') -Encoding utf8
        $entry.runnerExitCode=$code
        $entry.exitCode=$null
        foreach($line in $output){if([string]$line -match '^CHECKER_EXIT=(\d+)$'){$entry.exitCode=[int]$Matches[1]}}
        if($code-ne 0 -and $code-ne 1){$entry.result='blocked';throw "e2fsck -p returned $code. Stop the VM, copy the image first, then inspect it manually. If code 4: explicitly run e2fsck -y on the selected partition, recover files from lost+found, unmount and verify with e2fsck -fn. No automatic -y was run. See $stem.log"}
        $after=Read-At ($region.offset+1024) 1024
        $entry.afterState=[BitConverter]::ToUInt16($after,58)
        if([BitConverter]::ToUInt16($after,56)-ne 0xef53 -or $entry.afterState-ne 1){throw 'Checker returned success but the selected ext2 volume is not clean; writable startup blocked'}
        $entry.result='repaired'
    }
    $report.result='PASS'
} catch {$report.error=$_.Exception.Message;throw} finally {
    $report | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $ReportDirectory 'disk-check.json') -Encoding UTF8
}
