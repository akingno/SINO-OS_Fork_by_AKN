const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const {execute}=require('../../support/specialty'),{spawnSync}=require('node:child_process');
const hash=require('../../../tools/hash-file');
const mode=process.argv[2],directory=path.resolve(process.argv[3]||'.');
assert(['cold','performance'].includes(mode),'cold|performance <exact candidate build>|--list');
const names=mode==='cold'?['cold','linux']:['copy','cold','linux'];
if(process.argv[3]==='--list'){for(const n of names)console.log('ext2.'+mode+'.'+n);console.log(names.length+' cases');process.exit(0);}
const build=JSON.parse(fs.readFileSync(path.join(directory,'build.json'))),report={result:'FAIL',buildId:build.buildId,cases:[]};
const output=path.join(directory,'ext2-'+mode+'-report.json');
report.buildSourceSha256=build.sourceSha256;report.isoSha256=build.isoSha256;fs.writeFileSync(output,JSON.stringify(report,null,2));
const os=require('node:os');
report.environment={hostOS:os.platform()+' '+os.release(),hostCpu:os.cpus()[0].model,hostMemoryBytes:os.totalmem(),node:process.version,qemu:spawnSync(require('../../../tools/dev-run').qemuPath(),['--version'],{encoding:'utf8',windowsHide:true}).stdout.trim(),acceleration:'tcg',guestCpus:1,guestMemoryMiB:mode==='performance'?1024:4096,cache:'QEMU raw default cache; host cache not flushed',layout:'debugfs sequential non-sparse source, absent destination',transferBytes:65536};
const quote=s=>"'"+s.replaceAll("'","'\"'\"'")+"'";
function linux(folder,body,timeout=1800000){
 const validation=fs.existsSync(path.join(folder,'volume-1.img'));
 const input=validation?'volume-1.img':'source.bin';
 const outputs=validation?'cold-fsck.txt dump.txt hashes.txt source.bin copied.bin':'input.img input-fsck.txt prepare.txt';
 const script=`set -euo pipefail
export LC_ALL=C
host=$(mktemp -d /root/sino-b-host-XXXXXX)
work=$(mktemp -d /root/sino-b-local-XXXXXX)
cleanup(){ cd /root; if mountpoint -q "$host"; then umount "$host"; fi; rmdir "$host"; case "$work" in /root/sino-b-local-*) rm -rf -- "$work";; esac; }
trap cleanup EXIT
mount -t drvfs ${quote(folder)} "$host"
cp "$host/${input}" "$work/${input}"
cd "$work"
${body}
cp ${outputs} "$host/"
`;
 fs.writeFileSync(path.join(folder,'linux.sh'),script);
 const r=spawnSync('wsl.exe',['-d','Debian','-u','root','--cd','/root','--','bash','-s'],{input:script,encoding:'utf8',windowsHide:true,timeout,env:{...process.env,WSL_UTF8:'1'}});
 fs.writeFileSync(path.join(folder,'linux.log'),(r.stdout||'')+(r.stderr||''));assert.equal(r.status,0,'Linux evidence: '+folder);
}
async function vm(name,input,argument,timeout){
 const id='ext2.'+mode+'.'+name,start=Date.now(),label='ext2-'+mode+'-'+name;
 await execute({name:label,memoryMiB:mode==='performance'?1024:4096,cases:[{id,name}],volumes:()=>[{file:input,ideIndex:1,readonly:false}],async run(api){await api.check(name,async item=>{
   assert.equal(api.build.ext2Candidate,true);assert.equal(await api.value('ext2_boot_status'),0);
   const before=api.guestLog().length;
   let ioBefore,lowMin=Infinity,freeMin=Infinity,samples=0,latencyMax=0,nextSample=0;
   if(name==='copy'){ioBefore=await api.memory(api.symbols.disk_io_counts,12);report.memoryBefore=await api.command('mem');}
   const pid=await api.launch('brokerqa',argument);
   await api.until(async()=>{
     if(name==='copy'&&Date.now()>=nextSample){nextSample=Date.now()+1000;const start=Date.now(),memory=await api.command('mem');latencyMax=Math.max(latencyMax,Date.now()-start);const low=memory.match(/Low pool: (\d+) free/);assert(low);lowMin=Math.min(lowMin,Number(low[1]));freeMin=Math.min(freeMin,await api.value('free_pages'));++samples;assert(!/MEM reclaim (?:pid=|victim)/.test(api.guestLog().slice(before)),'Shell and copy survive without victim selection');}
     return api.guestLog().slice(before).includes('EXT2 CANDIDATE SHELL PASS');
   },'shell '+argument,timeout);await api.gone(pid);
   if(name==='copy'){const ticks=api.guestLog().slice(before).match(/EXT2 COPY ticks=(\d+)/);assert(ticks);item.copyTicks=Number(ticks[1]);item.bytes=1280*1024*1024;const ioAfter=await api.memory(api.symbols.disk_io_counts,12);report.copy={bytes:item.bytes,ticks:item.copyTicks,seconds:item.copyTicks/100,MiBps:128000/item.copyTicks,readSectors:(ioAfter.readUInt32LE(0)-ioBefore.readUInt32LE(0))>>>0,writeSectors:(ioAfter.readUInt32LE(4)-ioBefore.readUInt32LE(4))>>>0,flushes:(ioAfter.readUInt32LE(8)-ioBefore.readUInt32LE(8))>>>0,lowFreePagesMin:lowMin,freePagesMin:freeMin,samples,maximumObservationLatencyMs:latencyMax,metadataReads:'not separated from device reads',heapPeak:'not separately instrumented; total and low-pool usage sampled at 1 second'};report.memoryAfter=await api.command('mem');assert(lowMin>8192,'bounded low-pool pressure');}
 });}},directory);
 const result=JSON.parse(fs.readFileSync(path.join(directory,label+'-report.json')));assert.equal(result.result,'PASS');
 report.cases.push({...result.cases[0],milliseconds:Date.now()-start,vmReport:result.vmReport});
 return path.join(path.dirname(result.vmReport),'volume-1.img');
}
(async()=>{try{
 let input;
 if(mode==='performance'){
  const folder=fs.mkdtempSync(path.join(directory,'performance-input-'));
  const manifest=JSON.parse(fs.readFileSync(path.join(directory,'boot-manifest.json')));
  fs.writeFileSync(path.join(folder,'expected-readme'),Buffer.from(manifest.files.find(f=>f.name==='README.TXT').payload,'base64'));
  const crypto=require('node:crypto'),digest=crypto.createHash('sha256'),fd=fs.openSync(path.join(folder,'source.bin'),'wx'),block=Buffer.alloc(1024*1024);
  try{for(let i=0;i<1280;i++){for(let j=0;j<block.length;j++)block[j]=(j*31+(j>>>16)+i)&255;fs.writeSync(fd,block);digest.update(block);}}finally{fs.closeSync(fd);}
  fs.writeFileSync(path.join(folder,'source.sha256'),digest.digest('hex'));
  linux(folder,`truncate -s 4G input.img
mke2fs -q -F -t ext2 -b 4096 -I 256 -m 0 -O none,filetype,sparse_super,large_file,ext_attr -E lazy_itable_init=0 input.img
debugfs -w -R 'mkdir /user' input.img > prepare.txt 2>&1
debugfs -w -R 'write source.bin /user/large.bin' input.img >> prepare.txt 2>&1
e2fsck -fn input.img > input-fsck.txt 2>&1
! grep -Fq '? no' input-fsck.txt
`,600000);
  input=path.join(folder,'input.img');report.sourceSha256=fs.readFileSync(path.join(folder,'source.sha256'),'utf8').trim();report.input=folder;report.inputSha256=hash(input);
  input=await vm('copy',input,'ext2-perf',5400000);
 }else{
  const previous=JSON.parse(fs.readFileSync(path.join(directory,'ext2-candidate-report.json')));assert.equal(previous.result,'PASS');assert.equal(previous.buildId,build.buildId);input=path.join(path.dirname(previous.vmReport),'volume-1.img');
 }
 const cold=await vm('cold',input,mode==='performance'?'ext2-perf-cold':'ext2-cold',60000),folder=path.dirname(cold);
 linux(folder,`e2fsck -fn volume-1.img > cold-fsck.txt 2>&1
! grep -Fq '? no' cold-fsck.txt
debugfs -R 'dump /user/large.bin source.bin' volume-1.img > dump.txt 2>&1
debugfs -R 'dump /user/large-copy.bin copied.bin' volume-1.img >> dump.txt 2>&1
cmp source.bin copied.bin
sha256sum source.bin copied.bin > hashes.txt
`);
 const source=path.join(folder,'source.bin'),copied=path.join(folder,'copied.bin');assert.equal(hash(source),hash(copied));
 assert.equal(fs.statSync(copied).size,mode==='performance'?1280*1024*1024:21*1024*1024+137);
 if(mode==='performance')assert.equal(hash(copied),report.sourceSha256);
 assert.equal(require('../../../tools/dev-run').sources().sha256,build.sourceSha256,'source identity after offline validation');assert.equal(hash(build.iso),build.isoSha256,'ISO identity after offline validation');
 report.cases.push({id:'ext2.'+mode+'.linux',result:'PASS',bytes:fs.statSync(copied).size,sha256:hash(copied),evidence:folder});report.result='PASS';
}catch(e){report.error=e.stack;process.exitCode=1;}finally{fs.writeFileSync(output,JSON.stringify(report,null,2));console.log(report.result+' '+mode+'\nReport: '+output);}})();
