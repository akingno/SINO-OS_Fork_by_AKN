const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict'),{spawnSync}=require('node:child_process');
module.exports=function snapshot(file){const folder=path.dirname(file),q=s=>"'"+s.replaceAll("'","'\"'\"'")+"'";
 const script=`set -eu
export LC_ALL=C
work=$(mktemp -d /root/pavonis-snapshot-XXXXXX)
loop=
mkdir "$work/host" "$work/volume"
cleanup(){ cd /root; if mountpoint -q "$work/volume"; then umount "$work/volume"; fi; if [ -n "$loop" ]; then losetup -d "$loop"; fi; if mountpoint -q "$work/host"; then for attempt in $(seq 1 50); do if umount "$work/host" 2>"$work/unmount-error"; then break; fi; sleep 0.1; done; if mountpoint -q "$work/host"; then cat "$work/unmount-error" >&2; return 1; fi; fi; rm -f "$work/unmount-error"; rmdir "$work/volume" "$work/host" "$work"; }
trap cleanup EXIT
mount -t drvfs ${q(folder)} "$work/host"
e2fsck -fn "$work/host/${path.basename(file)}" > "$work/host/snapshot-fsck.txt" 2>&1
! grep -Fq '? no' "$work/host/snapshot-fsck.txt"
loop=$(losetup --find --show --read-only "$work/host/${path.basename(file)}")
mount -t ext2 -o ro "$loop" "$work/volume"
find "$work/volume" -mindepth 1 -print0 | while IFS= read -r -d '' entry; do
 relative="\${entry#"$work/volume/"}"
 printf '%s\\0' "$relative"
 if [ -d "$entry" ]; then printf 'd\\0\\0'; elif [ -f "$entry" ]; then printf 'f\\0'; base64 -w0 "$entry"; printf '\\0'; else exit 1; fi
done > "$work/host/snapshot.nul"
`;
 fs.writeFileSync(path.join(folder,'snapshot.sh'),script);const r=spawnSync('wsl.exe',['-d','Debian','-u','root','--cd','/root','--','bash','-s'],{input:script,encoding:'utf8',timeout:120000,windowsHide:true,env:{...process.env,WSL_UTF8:'1'}});fs.writeFileSync(path.join(folder,'snapshot.log'),(r.stdout||'')+(r.stderr||''));assert.equal(r.status,0,'ext2 snapshot Linux check');const fields=fs.readFileSync(path.join(folder,'snapshot.nul'),'utf8').split('\0');assert.equal(fields.pop(),'');assert.equal(fields.length%3,0);const records=new Map();for(let i=0;i<fields.length;i+=3)records.set('/home/'+fields[i],{dir:fields[i+1]==='d',data:Buffer.from(fields[i+2],'base64')});return records;};
