// Exercises the packaged launcher itself, not a reconstructed QEMU command.
const fs=require('node:fs'),path=require('node:path'),net=require('node:net');
const assert=require('node:assert/strict'),{spawnSync}=require('node:child_process');
const {QMP}=require('../../tools/qmp'),vm=require('../../tools/vm-config');
const {sources}=require('../../tools/dev-run'),hash=require('../../tools/hash-file');
const cases=['release.fresh','release.chinese-dirty'];
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
async function main(){
 if(process.argv[2]==='--list'){console.log(cases.join('\n')+'\n2 cases');return;}
 assert.equal(process.argv.length,3,'Pass an ordinary BuildOnly directory');
 const buildDir=path.resolve(process.argv[2]),build=JSON.parse(fs.readFileSync(path.join(buildDir,'build.json')));
 assert.equal(sources().sha256,build.sourceSha256);assert.equal(hash(build.bootDisk),build.bootImageSha256);
 const root=fs.mkdtempSync(path.join(buildDir,'release-')),report={result:'FAIL',buildId:build.buildId,cases:[]};
 try{for(const [index,id] of cases.entries()){
  const folder=path.join(root,index?'中文发行包':'fresh'),data=path.join(folder,'Data');fs.mkdirSync(data,{recursive:true});
  for(const name of ['SINO.img','launch.ps1','check-data.ps1','new-data.ps1','empty-data.ext2'])fs.copyFileSync(path.join(buildDir,name),path.join(folder,name));
  const old=path.join(data,'data.img');fs.writeFileSync(old,Buffer.from('old disk must remain untouched'));const oldHash=hash(old);
  if(index){const image=fs.readFileSync(path.join(folder,'empty-data.ext2'));image.writeUInt16LE(0,1082);fs.writeFileSync(path.join(data,'data-ext2.img'),image);}
  const server=net.createServer();await new Promise(r=>server.listen(0,'127.0.0.1',r));const port=server.address().port;await new Promise(r=>server.close(r));
  let q,pid;
  try{
   const output=path.join(folder,'launcher-output.txt'),fd=fs.openSync(output,'w');
   let run;
   try{run=spawnSync('powershell.exe',['-NoProfile','-ExecutionPolicy','Bypass','-File',path.join(folder,'launch.ps1'),'-HeadlessTest','-QmpPort',String(port)],{stdio:['ignore',fd,fd],windowsHide:true,timeout:180000});}finally{fs.closeSync(fd);}
   const pidFile=path.join(data,'test-process.pid');if(fs.existsSync(pidFile))pid=Number(fs.readFileSync(pidFile,'utf8').trim());
   assert.equal(run.status,0,'release launcher: '+fs.readFileSync(output,'utf8'));assert(pid>0);
   const deadline=Date.now()+30000;let screen='';
   while(Date.now()<deadline){
    if(!q){try{q=await new QMP(port).connect();}catch{q=null;await sleep(100);continue;}}
    const target=path.join(data,'screen.bin');await q.hmp('pmemsave 0xb8000 4000 screen.bin');
    const bytes=fs.readFileSync(target);screen=Array.from({length:2000},(_,i)=>String.fromCharCode(bytes[i*2])).join('');
    if(screen.includes('/ = /home/user (read-write)'))break;await sleep(100);
   }
   assert(screen.includes('/ = /home/user (read-write)'), 'writable workspace banner');
   report.profile=await vm.verify(q);const blocks=await q.call('query-block');fs.writeFileSync(path.join(folder,'query-block.json'),JSON.stringify(blocks,null,2));
   assert.equal(hash(path.join(folder,'SINO.img')),build.bootImageSha256);
   const boot=blocks.find(b=>b.device==='sino-volume-2');
   assert(boot?.inserted && !boot.inserted.ro);
   assert.equal(path.resolve(data,boot.inserted.file).toLowerCase(),path.join(folder,'SINO.img').toLowerCase());
   const block=blocks.find(b=>b.device==='sino-volume-0');assert(block&&block.inserted);
   assert.equal(path.resolve(data,block.inserted.file).toLowerCase(),path.join(data,'data-ext2.img').toLowerCase());
   assert.equal(hash(old),oldHash);const check=JSON.parse(fs.readFileSync(path.join(data,'disk-check','disk-check.json'),'utf8').replace(/^\uFEFF/,''));
   assert.equal(check.result,'PASS');assert.equal(!!check.attempted,!!index);
   report.cases.push({id,result:'PASS',folder});
  }finally{
   if(q){try{await q.call('quit');}catch{}q.close();}
   if(pid){for(let i=0;i<50;i++){try{process.kill(pid,0);}catch{pid=null;break;}await sleep(100);}if(pid)process.kill(pid);}
  }
 }
 assert.equal(sources().sha256,build.sourceSha256);report.result='PASS';
 }catch(e){report.error=e.stack;report.cases.push({id:cases[report.cases.length],result:'FAIL',error:e.message});process.exitCode=1;}
 finally{const file=path.join(root,'release-report.json');fs.writeFileSync(file,JSON.stringify(report,null,2));console.log(report.result+' release\nReport: '+file);}
}
main().catch(e=>{console.error(e);process.exitCode=1;});
