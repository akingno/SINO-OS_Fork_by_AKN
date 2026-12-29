const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const {execFileSync,spawnSync}=require('node:child_process');
const {tool}=require('../../../tools/host-tools'),{sources}=require('../../../tools/dev-run'),{generate}=require('../../../tools/ext2-image');
const ids=['writable','fallback','readonly','rollback'].map(n=>'ext2.startup.'+n);
if(process.argv[2]==='--list'){console.log(ids.join('\n')+'\n4 cases');process.exit(0);}
assert.equal(process.argv.length,3);const root=path.resolve(__dirname,'../../../..'),dir=fs.mkdtempSync(path.join(root,'Build Output/dev/runs/ext2-startup-')),identity=sources().sha256;
const report={result:'FAIL',sourceSha256:identity,cases:[]};
try{
 const saved=require('../../../tools/ext2-artifacts').read(path.resolve(process.argv[2]),identity);report.buildId=saved.build.buildId;
 for(const [name,bytes] of Object.entries(saved.images))fs.writeFileSync(path.join(dir,name),bytes);
 generate({output:path.join(dir,'no-user.img'),capacityBytes:16*1024**2,entries:[{path:'/lost+found',directory:true,mode:0o700,reserveBytes:12288}]});
 generate({output:path.join(dir,'no-program.img'),system:true,capacityBytes:256*1024,entries:[{path:'/boot',directory:true},{path:'/home/user',directory:true}]});
 const units=['fs/ext2/ext2','fs/ext2/write','fs/ext2/write_runtime','fs/ext2/write_reclaim','fs/ext2/write_metadata','fs/ext2/write_file','fs/ext2/write_directory','fs/ext2/mount','fs/ext2/startup','fs/block_device','fs/memory_device',...['mount','node','path','observation','io','directory','volume','reclaim'].map(n=>'vfs/'+n)].map(n=>path.join(root,'Source Code/src32',n+'.cpp'));
 const exe=path.join(dir,'startup.exe'),options={encoding:'utf8',windowsHide:true,timeout:120000};
 fs.writeFileSync(path.join(dir,'build.log'),execFileSync(tool('g++'),['-DPAVONIS_VFS_HOST','-std=c++17','-O2','-Wall','-Wextra','-Werror','-Wno-missing-field-initializers','-Wno-misleading-indentation','-fno-exceptions','-fno-rtti',path.join(__dirname,'host.cpp'),path.join(root,'Source Code/tests/host/vfs/synchronization.cpp'),...units,'-o',exe],options));
 const output=execFileSync(exe,[dir],options);fs.writeFileSync(path.join(dir,'output.log'),output);assert.deepEqual(output.trim().split(/\r?\n/),ids.map(n=>'PASS '+n));
 const quote=s=>"'"+s.replaceAll("'","'\"'\"'")+"'";
 const script=`set -eu
export LC_ALL=C
work=$(mktemp -d /root/pavonis-startup-XXXXXX)
cleanup(){ if mountpoint -q "$work"; then umount "$work" || return; fi; rmdir "$work"; }
trap cleanup EXIT
mount -t drvfs ${quote(dir)} "$work"
e2fsck -fn "$work/created-user.img" > "$work/fsck.txt" 2>&1
if grep -Fq '? no' "$work/fsck.txt"; then exit 1; fi
`;
 fs.writeFileSync(path.join(dir,'check.sh'),script);const r=spawnSync('wsl.exe',['-d','Debian','-u','root','--cd','/root','--','bash','-s'],{...options,input:script,env:{...process.env,WSL_UTF8:'1'}});fs.writeFileSync(path.join(dir,'linux.log'),(r.stdout||'')+(r.stderr||''));assert.equal(r.status,0,'Linux clean check');assert.equal(sources().sha256,identity);report.result='PASS';report.cases=ids.map(id=>({id,result:'PASS'}));
}catch(e){report.error=e.stack;fs.writeFileSync(path.join(dir,'failure.log'),String(e.stderr||e.stack));process.exitCode=1;}
const file=path.join(dir,'report.json');fs.writeFileSync(file,JSON.stringify(report,null,2));console.log(report.result+' startup '+report.cases.length+'/4\nReport: '+file);
