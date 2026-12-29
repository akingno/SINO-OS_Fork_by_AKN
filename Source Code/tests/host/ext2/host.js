const fs=require('node:fs'),path=require('node:path'),zlib=require('node:zlib'),assert=require('node:assert/strict'),crypto=require('node:crypto');
const {execFileSync}=require('node:child_process');
const {tool}=require('../../../tools/host-tools');
const groups={read:['block-1k','block-2k','block-4k','revision-zero','inode-stride','shared-xattr','sparse-1k','sparse-2k','sparse-4k','indexed-directory','metadata-special','partition-view','plain','read-counts','large-volume','child-mount'],reject:['unsupported-features','bad-geometry','bad-data-pointer','bad-directory','partial-io','allocation-rollback','mount-rollback','selection-identity','inode-state']};
const group=process.argv[2];assert(Object.hasOwn(groups,group),'Choose read or reject');
const names=groups[group].map(n=>'ext2.host.'+n);
const hash=b=>crypto.createHash('sha256').update(b).digest('hex');
function splitNul(bytes){const result=[];let start=0;for(let i=0;i<bytes.length;i++)if(bytes[i]===0){result.push(bytes.subarray(start,i));start=i+1;}assert.equal(start,bytes.length);return result;}
function prepare(dir){
  const fixtures=path.join(__dirname,'../../fixtures/ext2');
  for(const line of fs.readFileSync(path.join(fixtures,'SHA256SUMS'),'utf8').trim().split(/\r?\n/)){const [digest,name]=line.split(/\s+/);assert.equal(hash(fs.readFileSync(path.join(fixtures,name))),digest,'fixture hash '+name);}
  for(const name of fs.readdirSync(fixtures)){
    if(name.endsWith('.gz'))fs.writeFileSync(path.join(dir,name.slice(0,-3)),zlib.gunzipSync(fs.readFileSync(path.join(fixtures,name))));
    if(name.endsWith('-tree.nul')||name.endsWith('-hashes.nul'))fs.copyFileSync(path.join(fixtures,name),path.join(dir,name));
    if(name.endsWith('-super.txt')){
      const text=fs.readFileSync(path.join(fixtures,name),'utf8'),record=Buffer.alloc(24);
      const uuid=text.match(/Filesystem UUID:\s+([\da-f-]{36})/i)?.[1];if(uuid)Buffer.from(uuid.replaceAll('-',''),'hex').copy(record);
      const blocks=BigInt(text.match(/^Block count:\s+(\d+)/m)[1]),size=BigInt(text.match(/^Block size:\s+(\d+)/m)[1]);record.writeBigUInt64LE(blocks*size,16);
      fs.writeFileSync(path.join(dir,name.replace('-super.txt','-meta.bin')),record);
    }
  }
}
function checkDigests(dir,name){
  const fields=splitNul(fs.readFileSync(path.join(dir,name+'-tree.nul'))),rows=new Map();assert.equal(fields.length%12,0);
  for(let i=0;i<fields.length;i+=12)rows.set(fields[i+10].toString('hex'),{key:fields[i+1].toString(),size:BigInt(fields[i+6].toString()),type:fields[i].toString()});
  const sums=splitNul(fs.readFileSync(path.join(dir,name+'-hashes.nul')));let checked=0;
  for(const item of sums){const expected=item.subarray(0,64).toString(),filename=item.subarray(68);assert.equal(item.subarray(64,68).toString(),'  ./');const row=rows.get(filename.toString('hex'));assert(row&&row.type==='f');const data=row.size?fs.readFileSync(path.join(dir,'actual-'+name+'-'+row.key+'.bin')):Buffer.alloc(0);assert.equal(BigInt(data.length),row.size);assert.equal(hash(data),expected,'content digest '+name+'/'+filename.toString('hex'));checked++;}
  assert(checked>0);
}
if(process.argv.length===4&&process.argv[3]==='--list')console.log(names.join('\n')+'\n'+names.length+' cases');
else {
  assert.equal(process.argv.length,3);const root=path.resolve(__dirname,'../../../..'),runs=path.join(root,'Build Output/dev/runs');fs.mkdirSync(runs,{recursive:true});
  const dir=fs.mkdtempSync(path.join(runs,'ext2-'+group+'-')),exe=path.join(dir,'ext2.exe');const report={result:'FAIL',group,cases:[]};
  try {
    prepare(dir);
    const sources=['fs/ext2/ext2','fs/ext2/write','fs/ext2/write_runtime','fs/ext2/write_reclaim','fs/ext2/write_metadata','fs/ext2/write_file','fs/ext2/write_directory','fs/ext2/mount','fs/block_device',...['mount','node','path','observation','io','directory','volume','reclaim'].map(n=>'vfs/'+n)].map(n=>path.join(root,'Source Code/src32',n+'.cpp'));
    const options={encoding:'utf8',windowsHide:true,timeout:120000};
    const build=execFileSync(tool('g++'),['-DPAVONIS_VFS_HOST','-std=c++17','-O2','-Wall','-Wextra','-Werror','-Wno-missing-field-initializers','-Wno-misleading-indentation','-fno-exceptions','-fno-rtti',path.join(__dirname,'host.cpp'),path.join(root,'Source Code/tests/host/vfs/synchronization.cpp'),...sources,'-o',exe],options);fs.writeFileSync(path.join(dir,'build.log'),build);
    const output=execFileSync(exe,[dir,group],options);fs.writeFileSync(path.join(dir,'output.log'),output);
    const ids=output.trim().split(/\r?\n/).map(line=>{assert(line.startsWith('PASS '));return line.slice(5);});assert.deepEqual([...ids].sort(),[...names].sort());
    if(group==='read')for(const name of ['ext2-1024','ext2-2048','ext2-4096','rev0','plain','large'])checkDigests(dir,name);
    report.result='PASS';report.cases=ids.map(id=>({id,result:'PASS'}));
  }catch(e){report.error=e.stack;fs.writeFileSync(path.join(dir,'failure.log'),String(e.stderr||e.stack));process.exitCode=1;}
  const file=path.join(dir,'ext2-'+group+'-report.json');fs.writeFileSync(file,JSON.stringify(report,null,2));console.log(report.result+' ext2 '+group+': '+report.cases.length+' cases\nReport: '+file);
}
