const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict'),crypto=require('node:crypto');
const {spawnSync}=require('node:child_process'),{generate}=require('../../../tools/ext2-image'),{sources}=require('../../../tools/dev-run');
const names=['clean-no-tool','repair-raw','repair-partition','missing-tool','invalid-layout','open-image','manual-required','system-uuid','system-label','unlabelled','duplicate'];
if(process.argv[2]==='--list'){console.log(names.map(n=>'ext2.host-check.'+n).join('\n')+'\n'+names.length+' cases');process.exit(0);}
const dir=fs.mkdtempSync(path.resolve('Build Output/dev/runs/ext2-host-check-')),identity=sources().sha256,report={result:'FAIL',sourceSha256:identity,cases:[]};
const base=path.join(dir,'base.img');generate({output:base,capacityBytes:16*1024*1024,entries:[{path:'/user/kept',data:Buffer.from('committed bytes remain')},{path:'/user/second',data:Buffer.alloc(1024,88)},{path:'/lost+found',directory:true,mode:0o700,reserveBytes:12288}]});
const system=path.join(dir,'system.ext2');
generate({output:system,capacityBytes:1024*1024,system:true});
const uuid=fs.readFileSync(system).subarray(1128,1144);
const hash=b=>crypto.createHash('sha256').update(b).digest('hex');
try{for(const name of names){const folder=path.join(dir,name);fs.mkdirSync(folder);const image=path.join(folder,'data.img');let data=fs.readFileSync(base);if(name!=='clean-no-tool'&&name!=='open-image')data.writeUInt16LE(2,1082);
 let offset=0;if(name==='repair-partition'||name==='invalid-layout'){offset=2048*512;const disk=Buffer.alloc(data.length+offset);data.copy(disk,offset);disk[510]=0x55;disk[511]=0xaa;disk[450]=0x83;disk.writeUInt32LE(name==='invalid-layout'?0xffffffff:2048,454);disk.writeUInt32LE(data.length/512,458);data=disk;}
 if(name==='manual-required'){
   const block=1024<<data.readUInt32LE(1048),table=data.readUInt32LE(2048+8)*block,stride=data.readUInt16LE(1112),at=data.indexOf(Buffer.from('committed bytes remain')),target=at/block;
   let changed=false;for(let n=1;n<=data.readUInt32LE(1064);n++){const inode=table+(n-1)*stride;if(data.readUInt16LE(inode)===0x81a4&&data.readUInt32LE(inode+4)===1024){data.writeUInt32LE(target,inode+40);changed=true;break;}}assert(changed);
 }
 const skipped=['system-uuid','system-label','unlabelled'].includes(name);
 if(name==='system-uuid')uuid.copy(data,1128);
 if(name==='system-label')data.write('PAVO-SYSTEM',1144);
 if(name==='unlabelled')data.fill(0,1144,1160);
 if(name==='duplicate'){
   const disk=Buffer.alloc(1048576+2*data.length);disk.writeUInt16LE(0xaa55,510);
   for(let i=0;i<2;++i){
     const at=1048576+i*data.length,p=446+i*16;
     disk[p+4]=0x83;disk.writeUInt32LE(at/512,p+8);disk.writeUInt32LE(data.length/512,p+12);
     data.copy(disk,at);
   }
   data=disk;
 }
 fs.writeFileSync(image,data);const before=hash(data);fs.writeFileSync(path.join(folder,'before.img'),data);
 const script=path.resolve('Source Code/release/check-data.ps1');let args=['-NoProfile','-ExecutionPolicy','Bypass','-File',script,'-Image',image,'-SystemImage',system,'-ReportDirectory',folder];
 if(['clean-no-tool','missing-tool'].includes(name))args.push('-Distro','PAVONIS-no-such-distribution');
 if(name==='open-image'){const q=s=>"'"+s.replaceAll("'","''")+"'";args=['-NoProfile','-ExecutionPolicy','Bypass','-Command',`$f=[IO.File]::Open(${q(image)},'Open','ReadWrite','None');try{& ${q(script)} -Image ${q(image)} -SystemImage ${q(system)} -ReportDirectory ${q(folder)}}finally{$f.Dispose()}`];}
 const run=spawnSync('powershell.exe',args,{encoding:'utf8',windowsHide:true,timeout:180000});fs.writeFileSync(path.join(folder,'runner.log'),(run.stdout||'')+(run.stderr||''));
 const expected=skipped||['clean-no-tool','repair-raw','repair-partition'].includes(name);assert.equal(run.status===0,expected,name);const result=JSON.parse(fs.readFileSync(path.join(folder,'disk-check.json'),'utf8').replace(/^\uFEFF/,''));assert.equal(result.result,expected?'PASS':'FAIL');
 const after=fs.readFileSync(image);if(skipped||name==='duplicate'){
   assert(!result.attempted);assert.equal(hash(after),before);
   if(skipped)assert.equal(result.volumes[0].result,name==='unlabelled'?'ignored':'protected');
   else assert.match(result.error,/Multiple PAVONIS/);
 }else if(expected){assert.equal(after.readUInt16LE(offset+1082),1);const marker=Buffer.from('committed bytes remain'),at=data.indexOf(marker);assert(at>=0&&after.subarray(at,at+marker.length).equals(marker));if(name==='clean-no-tool'){assert(!result.attempted);assert.equal(hash(after),before);}else{assert(result.attempted);assert([0,1].includes(result.volumes[0].exitCode));assert.equal(result.volumes[0].offset,offset);}}
 else if(name==='manual-required'){assert.equal(result.volumes[0].exitCode,4);assert.match(result.error,/No automatic -y/);}else assert.equal(hash(after),before,'failed checker does not rewrite the image');
 report.cases.push({id:'ext2.host-check.'+name,result:'PASS',evidence:folder});
 }assert.equal(sources().sha256,identity);report.result='PASS';
}catch(e){report.error=e.stack;process.exitCode=1;}finally{fs.writeFileSync(path.join(dir,'report.json'),JSON.stringify(report,null,2));console.log(report.result+' host-check\nReport: '+path.join(dir,'report.json'));}
