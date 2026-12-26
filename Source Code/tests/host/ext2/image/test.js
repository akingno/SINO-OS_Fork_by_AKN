'use strict';
const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict'),crypto=require('node:crypto');
const {execFileSync,spawnSync}=require('node:child_process');
const {generate}=require('../../../../tools/ext2-image'),{tool}=require('../../../../tools/host-tools'),layout=require('../../../../tools/boot-layout');
const names=['memory','system','data','large','deterministic','overflow','invalid','linux'].map(n=>'ext2.image.'+n);
if(process.argv[3]==='--list') {console.log(names.join('\n')+'\n8 cases');process.exit(0);}
assert.equal(process.argv.length,4,"image requires this run build directory");
const root=path.resolve(__dirname,'../../../../..'),build=path.resolve(process.argv[3]),runs=path.join(root,'Build Output/dev/runs');fs.mkdirSync(runs,{recursive:true});
const dir=fs.mkdtempSync(path.join(runs,'ext2-image-')),report={sourceSha256:require('../../../../tools/dev-run').sources().sha256,result:'FAIL',cases:[]};
const hash=b=>crypto.createHash('sha256').update(b).digest('hex');
const checks=require('./checks');
const pass=n=>report.cases.push({id:'ext2.image.'+n,result:'PASS'});
function image(name,capacityBytes,entries) {
  generate({output:path.join(dir,name+'.img'),capacityBytes,entries,system:name==='system'});
  const rows=new Map([['','']]);let serial=0;
  for(const e of entries) {
    const filename=e.path.slice(1);let source='';
    if(!e.directory) {source=name+'-original-'+serial+++'.bin';fs.writeFileSync(path.join(dir,source),e.data);}
    rows.set(filename,source);let parent=path.posix.dirname(filename);while(parent!=='.'){if(!rows.has(parent))rows.set(parent,'');parent=path.posix.dirname(parent);}
  }
  const modes=new Map(entries.map(e=>[e.path.slice(1),e.mode===undefined?(e.directory?0o755:0o644):e.mode]));
  fs.writeFileSync(path.join(dir,name+'.nul'),[...rows].map(([p,f])=>[p,f,modes.get(p)??0o755].join('\0')+'\0').join(''));
  fs.writeFileSync(path.join(dir,name+'.uuid'),fs.readFileSync(path.join(dir,name+'.img')).subarray(1128,1144));
}
try {
  const artifacts=require('../../../../tools/ext2-artifacts');
  const saved=artifacts.read(build,report.sourceSha256);report.buildId=saved.build.buildId;report.buildDirectory=build;
  const manifest=JSON.parse(fs.readFileSync(path.join(build,'boot-manifest.json'))),iso=fs.readFileSync(path.join(build,'SINO.iso'));
  assert.equal(hash(iso),saved.build.isoSha256,'ISO identity');
  const catalog=iso.readUInt32LE(17*2048+71),sector=iso.readUInt32LE(catalog*2048+40);
  const boot=iso.subarray(sector*2048,sector*2048+layout.BOOT_SECTORS*512);
  assert.equal(hash(boot),manifest.sha256,'stale build manifest');
  const snx=manifest.files.map(f=>f.name).filter(name=>name.endsWith('.SNX'));
  if(!snx.includes('PROBE.SNX'))assert.deepEqual(snx,['CONHOST.SNX','GSH.SNX','GCMD.SNX']);
  else assert(snx.includes('HELLO.SNX'));
  const entries=[{path:'/home/user',directory:true},...manifest.files.map(f=>{
    const data=Buffer.from(f.payload,'base64');
    assert.equal(data.length,f.bytes);if(f.sha256)assert.equal(hash(data),f.sha256);
    return {path:'/boot/'+f.name.toLowerCase(),mode:f.name.endsWith('.SNX')?0o755:0o644,data};
  })];
  if(manifest.ext2System)assert.equal(hash(boot.subarray(layout.BOOT_SYSTEM_START_SECTOR*512)),hash(saved.images['system.ext2']));
  assert.equal(saved.images['system.ext2'].toString('hex',1144,1160),Buffer.from('SINO-SYSTEM\0\0\0\0\0').toString('hex'));
  image('system',layout.BOOT_SYSTEM_SECTORS*512,entries);image('data',16*1024**2,[{path:'/user',directory:true},{path:'/lost+found',directory:true,mode:0o700,reserveBytes:12288}]);
  assert.equal(hash(fs.readFileSync(path.join(dir,'system.img'))),hash(saved.images['system.ext2']));
  assert.equal(hash(fs.readFileSync(path.join(dir,'data.img'))),hash(saved.images['empty-data.ext2']));
  const large=Buffer.alloc(9*1024**2+137);for(let i=0;i<large.length;++i)large[i]=(i*37+(i>>>15))&255;
  const many=[{path:'/深目录/large.bin',data:large},{path:'/empty',data:Buffer.alloc(0)},{path:'/'+ 'x'.repeat(255),data:Buffer.from('long')}];
  for(let i=0;i<300;++i)many.push({path:'/many/f'+i,data:Buffer.from(String(i))});
  image('large',300*1024**2,many);
  generate({output:path.join(dir,'repeat.img'),system:true,capacityBytes:layout.BOOT_SYSTEM_SECTORS*512,entries:[...entries].reverse()});
  assert.equal(hash(fs.readFileSync(path.join(dir,'repeat.img'))),hash(fs.readFileSync(path.join(dir,'system.img'))));checks.uuid(dir);pass('deterministic');
  const failed=path.join(dir,'overflow.img');assert.throws(()=>generate({output:failed,capacityBytes:64*1024,entries:[{path:'/big',data:Buffer.alloc(64*1024)}]}),/capacity/);assert(!fs.existsSync(failed));
  assert.throws(()=>generate({output:failed,capacityBytes:8194*1024}),/metadata/);assert(!fs.existsSync(failed));pass('overflow');
  const {programs}=require('../../../../tools/user-programs');
  for(const name of ['gsh','probe','runtime','../bad','a'.repeat(28),'con'])
    assert.throws(()=>programs(true,[[name]]),/SNX name/);
  assert.throws(()=>programs(true,[['extra'],['extra']]),/SNX name/);
  for(const bad of [[{path:'/../bad',data:Buffer.alloc(0)}],[{path:'/a',data:Buffer.alloc(0)},{path:'/a',directory:true}],[{path:'/file',data:Buffer.alloc(0)},{path:'/file/child',directory:true}],[{path:'/a',directory:true,data:Buffer.alloc(0)}]])assert.throws(()=>generate({output:failed,capacityBytes:64*1024,entries:bad}));
  fs.writeFileSync(failed,'keep');assert.throws(()=>generate({output:failed,capacityBytes:64*1024}));assert.equal(fs.readFileSync(failed,'utf8'),'keep');fs.unlinkSync(failed);checks.inputs(dir,saved,report.sourceSha256);pass('invalid');
  const sources=['fs/ext2/ext2','fs/ext2/write','fs/ext2/write_runtime','fs/ext2/write_reclaim','fs/ext2/write_metadata','fs/ext2/write_file','fs/ext2/write_directory','fs/ext2/mount','fs/block_device','fs/memory_device',...['mount','node','path','observation','io','directory','volume','reclaim'].map(n=>'vfs/'+n)].map(n=>path.join(root,'Source Code/src32',n+'.cpp'));
  const options={encoding:'utf8',windowsHide:true,timeout:120000},exe=path.join(dir,'reader.exe');
  fs.writeFileSync(path.join(dir,'build.log'),execFileSync(tool('g++'),['-DSINO_VFS_HOST','-std=c++17','-O2','-Wall','-Wextra','-Werror','-Wno-missing-field-initializers','-Wno-misleading-indentation','-fno-exceptions','-fno-rtti',path.join(__dirname,'reader.cpp'),path.join(root,'Source Code/tests/host/vfs/synchronization.cpp'),...sources,'-o',exe],options));
  const output=execFileSync(exe,[dir],options);fs.writeFileSync(path.join(dir,'reader.log'),output);
  assert.deepEqual(output.trim().split(/\r?\n/),names.slice(0,4).map(n=>'PASS '+n));for(const n of ['memory','system','data','large'])pass(n);
  for(const name of ['system','data','large'])checks.metadata(fs.readFileSync(path.join(dir,name+'.img')));
  const badCounts=Buffer.from(saved.images['empty-data.ext2']);badCounts.writeUInt32LE(badCounts.readUInt32LE(1036)+1,1036);fs.writeFileSync(path.join(dir,'badcounts.img'),badCounts);
  const quote=s=>"'"+s.replaceAll("'","'\"'\"'")+"'";
  const script=`set -eu
export LC_ALL=C
work=$(mktemp -d /root/sino-image-check-XXXXXX)
cleanup() { if mountpoint -q "$work"; then umount "$work" || return; fi; rmdir "$work"; }
trap cleanup EXIT
mount -t drvfs ${quote(dir)} "$work"
{ cat /etc/os-release; e2fsck -V; } > "$work/linux-environment.txt" 2>&1
check_clean() {
 e2fsck -fn "$1" > "$2" 2>&1 || return $?
 if grep -Fq "? no" "$2"; then return 1; fi
}
for name in system data large; do
 check_clean "$work/$name.img" "$work/$name.fsck.txt"
done
if check_clean "$work/badcounts.img" "$work/badcounts.fsck.txt"; then exit 1; fi
grep -Fq "? no" "$work/badcounts.fsck.txt"
`;
  fs.writeFileSync(path.join(dir,'linux.sh'),script);
  const result=spawnSync('wsl.exe',['-d','Debian','-u','root','--cd','/root','--','bash','-s'],{...options,input:script,env:{...process.env,WSL_UTF8:'1'}});
  fs.writeFileSync(path.join(dir,'linux.log'),(result.stdout||'')+(result.stderr||''));assert.equal(result.status,0,'Debian fsck failed; see exact run logs');pass('linux');
  assert.deepEqual(report.cases.map(c=>c.id).sort(),[...names].sort());assert.equal(require('../../../../tools/dev-run').sources().sha256,report.sourceSha256,'source identity after test');report.result='PASS';
  report.artifacts=Object.fromEntries(['system.img','data.img','large.img'].map(n=>[n,hash(fs.readFileSync(path.join(dir,n)))]));
} catch(e) {report.error=e.stack;fs.writeFileSync(path.join(dir,'failure.log'),String(e.stderr||e.stack));process.exitCode=1;}
const file=path.join(dir,'report.json');fs.writeFileSync(file,JSON.stringify(report,null,2));console.log(report.result+' ext2-image '+report.cases.length+'/8\nReport: '+file);
