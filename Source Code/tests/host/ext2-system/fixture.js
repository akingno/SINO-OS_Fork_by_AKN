const fs=require('node:fs'),path=require('node:path'),zlib=require('node:zlib'),assert=require('node:assert/strict');
const {spawnSync}=require('node:child_process');
module.exports=function fixture(folder){
 const file=path.join(folder,'source-ext2.img');fs.writeFileSync(file,zlib.gunzipSync(fs.readFileSync(path.join(__dirname,'../../fixtures/ext2/ext2-4096.img.gz'))));
 const q=s=>"'"+s.replaceAll("'","'\"'\"'")+"'";
 const script=`set -eu\nexport LC_ALL=C\nwork=$(mktemp -d /root/pavonis-fixture-XXXXXX)\ntrap 'umount "$work"; rmdir "$work"' EXIT\nmount -t drvfs ${q(folder)} "$work"\ne2label "$work/source-ext2.img" PAVO\ndebugfs -w -R 'mkdir /user' "$work/source-ext2.img" > "$work/prepare.txt" 2>&1\ne2fsck -fn "$work/source-ext2.img" > "$work/input-fsck.txt" 2>&1\n! grep -Fq '? no' "$work/input-fsck.txt"\n`;
 fs.writeFileSync(path.join(folder,'prepare.sh'),script);const r=spawnSync('wsl.exe',['-d','Debian','-u','root','--cd','/root','--','bash','-s'],{input:script,encoding:'utf8',windowsHide:true,timeout:120000,env:{...process.env,WSL_UTF8:'1'}});fs.writeFileSync(path.join(folder,'prepare.log'),(r.stdout||'')+(r.stderr||''));assert.equal(r.status,0);return file;
};
