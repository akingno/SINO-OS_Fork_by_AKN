const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const {spawnSync}=require('node:child_process');
const quote=s=>"'"+s.replaceAll("'","'\"'\"'")+"'";
module.exports=dir=>{
  fs.copyFileSync(path.join(__dirname,'order-check.pl'),path.join(dir,'order-check.pl'));
  const script=`set -eu
work=$(mktemp -d /root/pavonis-write-order-XXXXXX)
mkdir "$work/windows" "$work/mount"
cleanup() {
  if mountpoint -q "$work/mount"; then umount "$work/mount" || return; fi
  if mountpoint -q "$work/windows"; then umount "$work/windows" || return; fi
  rm -rf --one-file-system -- "$work"
}
trap cleanup EXIT
mount -t drvfs ${quote(path.resolve(dir))} "$work/windows"
{ cat /etc/os-release; uname -r; e2fsck -V; grep -w ext2 /proc/filesystems; } > "$work/windows/order-environment.txt" 2>&1
perl "$work/windows/order-check.pl" "$work/windows" "$work" "$work/mount"
`;
  fs.writeFileSync(path.join(dir,'order-check.sh'),script);
  const r=spawnSync('wsl.exe',['-d','Debian','-u','root','--cd','/root','--','bash','-s'],{
    input:script,encoding:'utf8',windowsHide:true,timeout:1200000,env:{...process.env,WSL_UTF8:'1'}});
  fs.writeFileSync(path.join(dir,'order-linux.log'),(r.stdout||'')+(r.stderr||''));
  assert.equal(r.status,0,'write-order Debian replay failed; inspect exact state report and log');
};
