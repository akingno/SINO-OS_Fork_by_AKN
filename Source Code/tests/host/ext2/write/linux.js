const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const {spawnSync,execFileSync}=require('node:child_process');
const quote=s=>"'"+s.replaceAll("'","'\"'\"'")+"'";
function shell(dir,script,label) {
  fs.writeFileSync(path.join(dir,label+'.sh'),script);
  const result=spawnSync('wsl.exe',['-d','Debian','-u','root','--cd','/root','--','bash','-s'],{
    input:script,encoding:'utf8',windowsHide:true,timeout:120000,env:{...process.env,WSL_UTF8:'1'}});
  fs.writeFileSync(path.join(dir,label+'.log'),(result.stdout||'')+(result.stderr||''));
  assert.equal(result.status,0,label+' failed; inspect this run\'s exact fsck report and log');
}
module.exports=(dir,exe,options)=>{
  const script=`set -eu
export LC_ALL=C
work=$(mktemp -d /root/pavonis-write-check-XXXXXX)
mkdir "$work/windows" "$work/mount"
cleanup() { mountpoint -q "$work/mount" && umount "$work/mount"; mountpoint -q "$work/windows" && umount "$work/windows"; rm -rf --one-file-system -- "$work"; }
trap cleanup EXIT
mount -t drvfs ${quote(path.resolve(dir))} "$work/windows"
for image in "$work"/windows/result-*.img; do
  e2fsck -fn "$image" > "$image.fsck.txt" 2>&1
  if grep -Fq "? no" "$image.fsck.txt"; then exit 1; fi
done
for name in stage published; do
  cp "$work/windows/crash-$name.img" "$work/crash-$name.img"
  set +e
  e2fsck -fn "$work/crash-$name.img" > "$work/windows/crash-$name-before.txt" 2>&1
  before=$?
  e2fsck -p "$work/crash-$name.img" > "$work/windows/crash-$name-repair.txt" 2>&1
  repaired=$?
  set -e
  printf 'before=%s repair=%s\\n' "$before" "$repaired" > "$work/windows/crash-$name-status.txt"
  test "$before" = 4
  test "$repaired" = 0 -o "$repaired" = 1
  e2fsck -fn "$work/crash-$name.img" > "$work/windows/crash-$name-after.txt" 2>&1
  if grep -Fq "? no" "$work/windows/crash-$name-after.txt"; then exit 1; fi
  debugfs -R "dump /hello $work/hello-before" "$work/windows/ext2-1024.img" > /dev/null 2>&1
  debugfs -R "dump /hello $work/hello-after" "$work/crash-$name.img" > /dev/null 2>&1
  cmp "$work/hello-before" "$work/hello-after"
done
cp "$work/windows/result-ext2-1024.img" "$work/roundtrip.img"
mount -t ext2 -o loop "$work/roundtrip.img" "$work/mount"
test "$(wc -c < "$work/mount/pavonis-data")" = 448000
printf 'Linux to SINO\\n' > "$work/mount/linux-added"
sync
umount "$work/mount"
e2fsck -fn "$work/roundtrip.img" > "$work/windows/linux-roundtrip-fsck.txt" 2>&1
  if grep -Fq "? no" "$work/windows/linux-roundtrip-fsck.txt"; then exit 1; fi
cp "$work/roundtrip.img" "$work/windows/linux-roundtrip.img"
`;
  shell(dir,script,'linux-check');
  execFileSync(exe,[dir,'roundtrip'],options);
};
module.exports.prepare=dir=>shell(dir,`set -eu
export LC_ALL=C
work=$(mktemp -d /root/pavonis-write-fixtures-XXXXXX)
mkdir "$work/windows" "$work/mount"
cleanup() { mountpoint -q "$work/mount" && umount "$work/mount"; mountpoint -q "$work/windows" && umount "$work/windows"; rm -rf --one-file-system -- "$work"; }
trap cleanup EXIT
mount -t drvfs ${quote(path.resolve(dir))} "$work/windows"
cp "$work/windows/attrs.img" "$work/default-acl.img"
mount -t ext4 -o loop "$work/default-acl.img" "$work/mount"
mkdir "$work/mount/default-parent"
setfacl -m d:u:1234:rwx "$work/mount/default-parent"
getfacl "$work/mount/default-parent" > "$work/windows/default-acl-evidence.txt"
umount "$work/mount"
e2fsck -fn "$work/default-acl.img" > "$work/windows/default-acl-fsck.txt" 2>&1
  if grep -Fq "? no" "$work/windows/default-acl-fsck.txt"; then exit 1; fi
cp "$work/default-acl.img" "$work/windows/default-acl.img"
cp "$work/windows/stride512.img" "$work/inline.img"
mount -t ext4 -o loop "$work/inline.img" "$work/mount"
setfattr -n user.sino -v inline-preserve "$work/mount/hello"
getfattr -d "$work/mount/hello" > "$work/windows/inline-evidence.txt"
umount "$work/mount"
e2fsck -fn "$work/inline.img" > "$work/windows/inline-fsck.txt" 2>&1
  if grep -Fq "? no" "$work/windows/inline-fsck.txt"; then exit 1; fi
cp "$work/inline.img" "$work/windows/inline.img"
`,'linux-prepare');
module.exports.results=dir=>shell(dir,`set -eu
export LC_ALL=C
work=$(mktemp -d /root/pavonis-write-results-XXXXXX)
cleanup() { mountpoint -q "$work" && umount "$work"; rmdir "$work"; }
trap cleanup EXIT
mount -t drvfs ${quote(path.resolve(dir))} "$work"
for image in "$work"/result-*.img; do
  e2fsck -fn "$image" > "$image.fsck.txt" 2>&1
  if grep -Fq "? no" "$image.fsck.txt"; then exit 1; fi
done
`,'linux-results');
