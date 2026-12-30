param([Parameter(Mandatory=$true)][string]$Image,
      [Parameter(Mandatory=$true)][string]$SystemImage,
      [Parameter(Mandatory=$true)][string]$ReportDirectory,
      [string]$Distro='Debian')
$ErrorActionPreference='Stop'
$report=@{result='FAIL';image=[IO.Path]::GetFullPath($Image);environment="WSL $Distro /usr/sbin/e2fsck";volumes=@();attempted=$false}
New-Item -ItemType Directory -Force -Path $ReportDirectory | Out-Null
function Read-At([long]$offset,[int]$length,[string]$file=$report.image) {
    $bytes=New-Object byte[] $length
    $stream=[IO.File]::Open($file,'Open','Read','None')
    try {if($offset -lt 0 -or $offset+$length -gt $stream.Length){throw 'Image range out of bounds'};$stream.Position=$offset;if($stream.Read($bytes,0,$length)-ne $length){throw 'Short image read'}}finally{$stream.Dispose()}
    return ,$bytes
}
function Quote-Bash([string]$text) { return "'"+$text.Replace("'","'"+'"'+"'"+'"'+"'")+"'" }
function Get-VolumeId([byte[]]$sb) { return [BitConverter]::ToString($sb,104,16) }
function Get-VolumeLabel([byte[]]$sb) { return [Text.Encoding]::ASCII.GetString($sb,120,16).TrimEnd([char]0) }
function Get-SystemId {
    $file=[IO.Path]::GetFullPath($SystemImage)
    $offset=0L
    if ([IO.Path]::GetExtension($file) -ine '.ext2') {
        $mbr=Read-At 0 512 $file
        if ([Text.Encoding]::ASCII.GetString($mbr,384,8) -cne 'PAVOHD01' -or
            [BitConverter]::ToUInt16($mbr,510) -ne 0xaa55 -or $mbr[446] -ne 128 -or $mbr[450] -ne 131 -or
            [BitConverter]::ToUInt32($mbr,454) -ne [BitConverter]::ToUInt32($mbr,400)) { throw 'Invalid PAVONIS boot partition' }
        $offset=512L*[BitConverter]::ToUInt32($mbr,454)
        $length=[BitConverter]::ToUInt32($mbr,404)
        if ($offset -ne 1MB -or $length -lt 4096 -or $length % 4096 -or
            $length -gt 512L*[BitConverter]::ToUInt32($mbr,458) -or $offset+$length -gt (Get-Item -LiteralPath $file).Length) {
            throw 'Invalid system range'
        }
    }
    $sb=Read-At ($offset+1024) 1024 $file
    $id=Get-VolumeId $sb
    if ([BitConverter]::ToUInt16($sb,56) -ne 0xef53 -or [BitConverter]::ToUInt32($sb,76) -ne 1 -or
        (Get-VolumeLabel $sb) -cne 'PAVO-SYSTEM' -or $id -eq [BitConverter]::ToString((New-Object byte[] 16))) {
        throw 'Missing or invalid PAVO-SYSTEM identity'
    }
    if ($mbr -and ([BitConverter]::ToUInt32($sb,24) -ne 2 -or 4096L*[BitConverter]::ToUInt32($sb,4) -ne $length)) { throw "System ext2 size mismatch" }
    if ($mbr -and $id -ne [BitConverter]::ToString($mbr,408,16)) { throw "Boot UUID mismatch" }
    return $id
}
try {
    $report.systemUuid=Get-SystemId
    $item=Get-Item -LiteralPath $report.image
    if($item.PSIsContainer -or $item.Length -lt 2048 -or $item.Length%512){throw 'Expected a sector-aligned image file'}
    # Windows exclusive open rejects a QEMU/other open image, including clean fast path.
    $head=Read-At 0 2048
    $regions=@()
    if([Text.Encoding]::ASCII.GetString($head,512,8) -ceq 'EFI PART'){throw 'GPT is unsupported'}
    if($head[510]-eq 0x55 -and $head[511]-eq 0xaa){
        for($i=0;$i-lt 4;$i++){
            $p=446+16*$i;$type=$head[$p+4]
            if([BitConverter]::ToString($head,$p,16) -eq [BitConverter]::ToString((New-Object byte[] 16))){continue}
            if(!$type -or $head[$p] -notin @(0,128)){throw 'Invalid MBR entry'}
            if($type-in @(5,15,133,238)){throw 'GPT/extended partitions are unsupported; inspect the exact image manually'}
            $start=512L*[BitConverter]::ToUInt32($head,$p+8);$bytes=512L*[BitConverter]::ToUInt32($head,$p+12)
            if($start-lt 512 -or $bytes-lt 2048 -or $start+$bytes-gt $item.Length){throw 'Invalid MBR partition bounds'}
            foreach($other in $regions){if($start-lt $other.offset+$other.bytes -and $other.offset-lt $start+$bytes){throw 'Overlapping MBR partitions'}}
            $regions+=@{offset=$start;bytes=$bytes}
        }
    } else {
        if($head[510]-eq 0x55 -or $head[511]-eq 0xaa -or ($head[446..509] -ne 0)){throw 'Malformed MBR'}
        $regions+=@{offset=0L;bytes=$item.Length}
    }
    $candidates=@()
    foreach($region in $regions){
        $sb=Read-At ($region.offset+1024) 1024
        if([BitConverter]::ToUInt16($sb,56)-ne 0xef53){continue}
        $entry=@{offset=$region.offset;bytes=$region.bytes;beforeState=[BitConverter]::ToUInt16($sb,58);result='ignored';exitCode=$null;uuid=(Get-VolumeId $sb);label=(Get-VolumeLabel $sb)}
        $report.volumes+=,$entry
        if($entry.uuid -eq $report.systemUuid -or $entry.label -ceq 'PAVO-SYSTEM'){$entry.result='protected';continue}
        if(![string]::Equals($entry.label, 'PAVO', [StringComparison]::Ordinal)){continue}
        $candidates+=$entry
    }
    if($candidates.Count -gt 1){throw 'Multiple PAVONIS volumes. No repair attempted.'}
    foreach($entry in $candidates){
        $region=$entry
        $entry.result='clean'
        if($entry.beforeState-eq 1){continue}
        $report.attempted=$true
        $folder=Quote-Bash ([IO.Path]::GetDirectoryName($report.image))
        $filename=Quote-Bash ([IO.Path]::GetFileName($report.image))
        $script=@'
set -eu
export LC_ALL=C
command -v /usr/sbin/e2fsck >/dev/null
host=$(mktemp -d /root/pavonis-check-XXXXXX)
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
        if([BitConverter]::ToUInt16($after,56)-ne 0xef53 -or $entry.afterState-ne 1 -or (Get-VolumeId $after) -ne $entry.uuid -or (Get-VolumeLabel $after) -cne $entry.label){throw 'Checker returned a changed identity or unclean volume; writable startup blocked'}
        $entry.result='repaired'
    }
    $report.result='PASS'
} catch {$report.error=$_.Exception.Message;throw} finally {
    $report | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $ReportDirectory 'disk-check.json') -Encoding UTF8
}
