const fs=require('node:fs'),path=require('node:path'),zlib=require('node:zlib'),assert=require('node:assert/strict');
const {execFileSync}=require('node:child_process');
const {createHash}=require('node:crypto');
const {tool}=require('../../../../tools/host-tools');
const group=process.argv[2];
const stateNames=['state-admission','state-roundtrip','state-blockers','state-failures','limits-time'];
const names=(group==='order'?['order.append','order.grow','order.create','order.mkdir','order.mkdir-expand','order.publish-absent','order.replace','order.replace-attributes','order.remove','order.hardlink-remove','order.rmdir','order.rename','order.rename-sector','order.rename-directory']:group==='faults'?['create-boundaries','mkdir-boundaries','remove-boundaries','rename-boundaries','truncate-boundaries','stage-boundaries','reclaim-boundaries','commit-boundaries']:group==='backend'?[...stateNames,'formats','sparse-truncate','directories','publish','orphan-cleanup','attributes','indexed','flags','no-space','no-memory','write-failures','publish-failures','reclaim-failure','performance','linux-interop']:[]).map(n=>'ext2.write.'+n);
assert(['backend','faults','order'].includes(group),'Choose write, write-faults or write-order through test-ext2.js');
if(process.argv[3]==='--list') {
  assert(process.argv.length===4); console.log(names.join('\n')+'\n'+names.length+' cases');
} else {
  assert(process.argv.length===3);
  const root=path.resolve(__dirname,'../../../../..'),source=path.join(root,'Source Code');
  const runs=path.join(root,'Build Output/dev/runs');fs.mkdirSync(runs,{recursive:true});
  const dir=fs.mkdtempSync(path.join(runs,'ext2-write-'+group+'-')),exe=path.join(dir,group+'.exe');
  const sourceIdentity=require('../../../../tools/dev-run').sources;
  const report={sourceSha256:sourceIdentity().sha256,result:'FAIL',cases:[],scope:group==='order'?'production sector traces, exhaustive flush-window subsets, Linux fsck and readonly content checks':group==='backend'?'production writable ext2 backend and VFS on private Linux images, with Linux fsck and roundtrip':'production writable ext2 per-write and flush fault boundaries; Linux fsck on normal baselines'};
  try {
    const fixtures=path.join(source,'tests/fixtures/ext2');
    const hashes=new Map(fs.readFileSync(path.join(fixtures,'SHA256SUMS'),'utf8').trim().split(/\r?\n/).map(line=>{const [hash,file]=line.split(/\s+/);return [file,hash];}));
    for(const name of ['ext2-1024','ext2-2048','ext2-4096','rev0','plain','stride512','attrs']) {
      const filename=name+'.img.gz',bytes=fs.readFileSync(path.join(fixtures,filename));
      assert.equal(createHash('sha256').update(bytes).digest('hex'),hashes.get(filename));
      fs.writeFileSync(path.join(dir,name+'.img'),zlib.gunzipSync(bytes));
    }
    const units=['fs/ext2/ext2','fs/ext2/mount','fs/ext2/write','fs/ext2/write_runtime','fs/ext2/write_reclaim','fs/ext2/write_metadata','fs/ext2/write_file','fs/ext2/write_directory','fs/block_device',...['mount','node','path','observation','io','directory','volume','reclaim'].map(n=>'vfs/'+n)];
    const args=['-DSINO_VFS_HOST','-std=c++17','-O2','-Wall','-Wextra','-Werror','-Wno-missing-field-initializers','-fno-exceptions','-fno-rtti',
      path.join(__dirname,group+'.cpp'),path.join(source,'tests/host/vfs/synchronization.cpp'),...units.map(n=>path.join(source,'src32',n+'.cpp')),'-o',exe];
    const options={encoding:'utf8',windowsHide:true,timeout:120000};
    fs.writeFileSync(path.join(dir,'build.log'),execFileSync(tool('g++'),args,options));
    if(group==='backend') require('./linux').prepare(dir);
    const output=execFileSync(exe,[dir],{...options,timeout:600000});fs.writeFileSync(path.join(dir,'output.log'),output);
    const ids=output.trim().split(/\r?\n/).map(line=>{assert(line.startsWith('PASS '));return line.slice(5);});
    assert.deepEqual(ids,group==='backend'?names.slice(0,-1):names);
    if(group==='backend') { require('./linux')(dir,exe,options); ids.push(names.at(-1)); }
    if(group==='faults') require('./linux').results(dir);
    if(group==='order') {
      require('./order-linux')(dir);
      report.states=Object.fromEntries(names.map(id=>{const name=id.slice('ext2.write.order.'.length);return [name,JSON.parse(fs.readFileSync(path.join(dir,'order-'+name+'-summary.json'),'utf8'))];}));
    }
    assert.equal(sourceIdentity().sha256,report.sourceSha256,'source identity after host run');
    report.result='PASS';report.cases=ids.map(id=>({id,result:'PASS'}));
  } catch(error) {
    report.error=error.stack;fs.writeFileSync(path.join(dir,'failure.log'),String(error.stderr||error.stack));
    if(error.stdout) fs.writeFileSync(path.join(dir,'partial-output.log'),error.stdout);
    process.exitCode=1;
  }
  const file=path.join(dir,group+'-report.json');fs.writeFileSync(file,JSON.stringify(report,null,2));
  console.log(report.result+' ext2 write '+group+': '+report.cases.length+' cases\nReport: '+file);
}
