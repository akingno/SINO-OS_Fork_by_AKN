const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict'),crypto=require('node:crypto');
const {spawnSync}=require('node:child_process');
const {generate}=require('../../../../tools/ext2-image');
const artifacts=require('../../../../tools/ext2-artifacts');
const sha=b=>crypto.createHash('sha256').update(b).digest();
exports.metadata=bytes=>{
  const sb=bytes.subarray(1024,2048),size=1024<<sb.readUInt32LE(24),first=size===1024?1:0,blocks=bytes.length/size,groups=Math.ceil((blocks-first)/(size*8)),length=Math.ceil(groups*32/size)*size;
  assert.equal(sb.readUInt32LE(4),blocks);assert.equal(sb.readUInt32LE(32),size*8);assert.equal(sb.readUInt16LE(88),128);
  const table=bytes.subarray((first+1)*size,(first+1)*size+length);
  for(let g=0;g<groups;++g){
    const start=(first+g*size*8)*size,expected=Buffer.from(sb);expected.writeUInt16LE(g,90);
    assert.deepEqual(g===0?sb:bytes.subarray(start,start+1024),expected,'backup superblock '+g);
    assert.deepEqual(bytes.subarray(start+size,start+size+length),table,'backup descriptor table '+g);
  }
};
exports.inputs=(dir,saved,sourceSha)=>{
  const target=path.join(dir,'cli.img'),manifest=path.join(dir,'cli.json'),input=path.join(dir,'source.txt'),generator=path.resolve(__dirname,'../../../../tools/ext2-image.js');
  fs.writeFileSync(input,'source input\n');
  const spec={capacityBytes:65536,entries:[{path:'/file',source:'source.txt',mode:0o600}]};fs.writeFileSync(manifest,JSON.stringify(spec));
  const options={encoding:'utf8',windowsHide:true,cwd:path.dirname(dir)};
  assert.equal(spawnSync(process.execPath,[generator,manifest,target],options).status,0,'CLI source relative to manifest');
  const expected=path.join(dir,'source-expected.img');generate({output:expected,capacityBytes:65536,entries:[{path:'/file',data:Buffer.from('source input\n'),mode:0o600}]});assert.deepEqual(fs.readFileSync(target),fs.readFileSync(expected));
  assert.notEqual(spawnSync(process.execPath,[generator],options).status,0,'CLI usage');
  assert.notEqual(spawnSync(process.execPath,[generator,manifest,target],options).status,0,'CLI no clobber');assert.deepEqual(fs.readFileSync(target),fs.readFileSync(expected));
  assert.throws(()=>generate({output:path.join(dir,'bad-source.img'),capacityBytes:65536,entries:[{path:'/file',source:dir}]}),/regular file/);
  const interrupted=path.join(dir,'interrupted.img'),original=fs.writeSync;
  try {fs.writeSync=()=>{throw Error('injected write failure');};assert.throws(()=>generate({output:interrupted,capacityBytes:65536}),/injected write failure/);}finally{fs.writeSync=original;}
  assert(!fs.existsSync(interrupted));assert(!fs.readdirSync(dir).some(n=>n.startsWith('interrupted.img.tmp-')),'failed output removes temporary file');
  const fake=path.join(dir,'stale-build');fs.mkdirSync(fake);fs.writeFileSync(path.join(fake,'build.json'),JSON.stringify({...saved.build,sourceSha256:'stale'}));assert.throws(()=>artifacts.read(fake,sourceSha),/source identity/);
  fs.writeFileSync(path.join(fake,'build.json'),JSON.stringify(saved.build));
  for(const [name,bytes] of Object.entries(saved.images))fs.writeFileSync(path.join(fake,name),bytes);
  const damaged=Buffer.from(saved.images['system.ext2']);damaged[1024]^=1;fs.writeFileSync(path.join(fake,'system.ext2'),damaged);assert.throws(()=>artifacts.read(fake,sourceSha),/artifact hash/);
};
exports.uuid=dir=>{
  const out=path.join(dir,'uuid.img');generate({output:out,capacityBytes:65536});
  // Independent golden tree: root inode 2, '.' (12 bytes) and '..' (1012).
  const directory=Buffer.alloc(1024);for(const [at,len,name] of [[0,12,'.'],[12,1012,'..']]){directory.writeUInt32LE(2,at);directory.writeUInt16LE(len,at+4);directory[at+6]=name.length;directory[at+7]=2;directory.write(name,at+8);}
  const expected=sha(Buffer.concat([Buffer.from('65536/\0'+'493\0'+'1\0'+'1024\0'),directory])).subarray(0,16);
  assert.deepEqual(fs.readFileSync(out).subarray(1128,1144),expected,'content UUID golden value');
};
