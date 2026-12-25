const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),zlib=require('node:zlib');
const {runSpecialty}=require('../../support/specialty');
const {RunSession,words}=require('../../../tools/run-channel');
const fixture=process.argv.splice(2,1)[0];
assert(['ext2-1024','ext2-2048','ext2-4096','rev0'].includes(fixture),'Choose ext2-1024/ext2-2048/ext2-4096/rev0');
const names=fixture==='ext2-4096'?['basic','directory','wide','dispatch','delegation','hardlink','close-flight','output-flight']:fixture==='rev0'?['directory']:['basic','wide'];
const cases=names.map(name=>({id:'ext2.ring3.'+fixture+'.'+name,name}));
const fixtures=path.join(__dirname,'../../fixtures/ext2');
function nul(bytes){const list=[];let begin=0;for(let i=0;i<bytes.length;++i)if(bytes[i]===0){list.push(bytes.subarray(begin,i));begin=i+1;}assert.equal(begin,bytes.length);return list;}
const rows=nul(fs.readFileSync(path.join(fixtures,fixture+'-tree.nul'))),tree=[];
for(let i=0;i<rows.length;i+=12)tree.push({kind:rows[i].toString(),inode:BigInt(rows[i+1].toString()),size:BigInt(rows[i+6].toString()),allocated:BigInt(rows[i+7].toString())*512n,name:rows[i+10]});
const hashes=new Map(nul(fs.readFileSync(path.join(fixtures,fixture+'-hashes.nul'))).map(row=>[row.subarray(68).toString('hex'),row.subarray(0,64).toString()]));
function fnv(bytes,h=2166136261){for(const b of bytes)h=Math.imul(h^b,16777619)>>>0;return h;}
function children(directory){return tree.filter(row=>{const n=row.name,last=n.lastIndexOf(47);return n.length&&n.subarray(0,last<0?0:last).equals(directory)&&(directory.length?last>=0:last<0);});}
function summary(directory){let count=0,sum=0,xor=0;for(const row of children(Buffer.from(directory))){const leaf=row.name.subarray(row.name.lastIndexOf(47)+1),tail=Buffer.alloc(9);tail[0]=fixture==='rev0'?0:({f:1,d:2,l:3}[row.kind]||4);tail.writeBigUInt64LE(row.inode,1);const h=fnv(tail,fnv(leaf));sum=(sum+h)>>>0;xor=(xor^h)>>>0;++count;}return[count,sum,xor];}
runSpecialty({name:'ext2-ring3-'+fixture,cases,
  volumes(folder){const file=path.join(folder,'source-ext2.img');fs.writeFileSync(file,zlib.gunzipSync(fs.readFileSync(path.join(fixtures,fixture+'.img.gz'))));return[{file,ideIndex:1,readonly:false,verifyUnchanged:true}];},
  async run(api){
    assert.equal(await api.value('ext2_boot_status'),0);const baseline=await api.resources();const session=new RunSession(api.channel);await session.hello();
    const normal=1|4|8|128;
    async function run(mode,args=[],input=Buffer.alloc(0),rights=normal){const r=await session.run('/boot/ext2qa.snx',[mode,...args],input,{timeoutTicks:10000,rootRights:rights});assert.equal(r.reason,1,'completion '+mode);assert.equal(r.code,0,mode+': '+r.stderr.toString());assert.equal(r.stderr.length,0);assert.equal(r.incomplete,false);return r.stdout;}
    for(const name of names)await api.check(name,async()=>{
      if(name==='basic'){
        const files=tree.filter(r=>r.kind==='f'&&!r.name.equals(Buffer.from('sparse'))&&(!r.name.includes(47)||r.name.toString().endsWith('/leaf')));
        const input=Buffer.concat(files.flatMap(r=>[r.name,Buffer.from([0])]));assert(input.length<4096);
        const result=await run('basic',[],input);assert.equal(result.length,files.length*56);
        files.forEach((r,i)=>{const at=i*56;assert.equal(result.readBigUInt64LE(at),r.size);assert.equal(result.readBigUInt64LE(at+8),r.allocated);assert.equal(result.readBigUInt64LE(at+16),r.inode);assert.equal(result.subarray(at+24,at+56).toString('hex'),hashes.get(r.name.toString('hex')),'Linux SHA256 '+r.name.toString());});
      }else if(name==='directory'){
        const result=await run('directory');assert.equal(result.length,6*16);
        ['','indexed','gaps'].forEach((dir,d)=>{for(let size=0;size<2;++size){const at=(d*2+size)*16;assert.deepEqual([0,4,8].map(n=>result.readUInt32LE(at+n)),summary(dir),dir+' enumeration '+size);}});
        assert(result.readUInt32LE(4*16+12)>0,'zero-entry page makes progress through deleted records');
      }else if(name==='wide'){
        const block=Number(fixture.split('-')[1]),n=BigInt(block/4),b=BigInt(block),bounds=[0n,12n*b,(12n+n)*b,(12n+n+n*n)*b,4294967296n,5368709120n];
        const markers=[0n,12n*b-1n,12n*b,(12n+n)*b-1n,(12n+n)*b,(12n+n+n*n)*b-1n,(12n+n+n*n)*b,4294967294n,4294967298n,5368709120n];
        const result=await run('wide',[String(block)]);assert.equal(result.length,104);assert.equal(result.readBigUInt64LE(),5368709243n);
        bounds.forEach((boundary,i)=>{const offset=boundary>4n?boundary-4n:0n,expected=Buffer.alloc(16);for(const marker of markers)for(let j=0;j<4;++j){const at=marker+BigInt(j)-offset;if(at>=0n&&at<16n)expected[Number(at)]=Buffer.from('EXT2')[j];}assert(result.subarray(8+i*16,24+i*16).equals(expected),'wide boundary '+boundary);});
      }else if(name==='dispatch'){
        assert.equal((await run('dispatch')).toString(),'dispatch');assert.equal((await run('audit',[],Buffer.alloc(0),255)).toString(),'dispatch');
        for(const [mode,rights]of[['commit-denied',normal],['commit-readonly',255]]){const before=await api.value('disk_wait_stats');assert.equal((await run(mode,[],Buffer.alloc(0),rights)).toString(),'commit');assert.equal(await api.value('disk_wait_stats'),before,'commit performs no device command');}
        const offset=api.guestLog().length, pending=run('failed-opens');
        await api.until(()=>api.guestLog().slice(offset).includes('EXT2 failed opens before'),'failed opens before');
        const beforeHandles=(await api.memory(api.symbols.identifier_stats+24,8)).readBigUInt64LE();
        await api.until(()=>api.guestLog().slice(offset).includes('EXT2 failed opens after'),'failed opens after');
        assert.equal((await api.memory(api.symbols.identifier_stats+24,8)).readBigUInt64LE(),beforeHandles,'unpublished opens consume no cookies');
        assert.equal((await pending).toString(),'failed-opens');
        const malformed=await session.rpc(8,Buffer.concat([words(256),RunSession.encodeStart('/boot/ext2qa.snx',['ready'],Buffer.alloc(0),100)]));assert.equal(malformed.status,-1,'cannot grant execute from ext2');
      }else if(name==='delegation')assert.equal((await run('delegation')).toString(),'delegated');
      else if(name==='close-flight'||name==='output-flight'){
        const label=name==='close-flight'?'close':'output',rounds=label==='close'?24:16,offset=api.guestLog().length;
        const token=await session.start('/boot/ext2qa.snx',[name],Buffer.alloc(0),10000,normal);
        let succeeded=false;
        try {
          for(let round=0;round<rounds;++round){
            await api.until(async()=>{
              const result=await session.poll(token);
              if(result)throw Error('flight ended early: '+(await session.read(token,2)).toString());
              return api.guestLog().slice(offset).includes('EXT2 '+label+' ready '+round+'\n');
            },'flight ready '+round);
            await api.command('disktest 0 20');
          }
          let result;await api.until(async()=>!!(result=await session.poll(token)),'flight completion');
          assert.equal(result.reason,1);assert.equal(result.code,0,(await session.read(token,2)).toString());
          assert.equal((await session.read(token,1)).toString(),name);
          assert.equal((api.guestLog().slice(offset).match(/ATA test delayed wait/g)||[]).length,rounds,'each operation crosses a delayed device wait');
          succeeded=true;
        } finally {try{await session.release(token);}catch(error){if(succeeded)throw error;}}
      }
      else {const result=await run('hardlink');assert.equal(result.readBigUInt64LE(),tree.find(r=>r.name.equals(Buffer.from('hello'))).inode);}
    });
    // A fresh HELLO releases this session's cached root grants. No test-only unmount.
    const replacement=new RunSession(api.channel);await replacement.hello();
    await api.until(async()=>await api.value('vfs_live_nodes')===0&&await api.value('vfs_open_states')===0,'all probe and session open states released');
    assert.equal(await api.value('ext2_inode_pins'),0);assert.equal(await api.value('ext2_temporary_buffers'),0);
    assert.equal(await api.value('vfs_volume_claims'),2);
    assert.equal((await api.memory(api.symbols.vfs_mount_references,8)).readBigUInt64LE(),2n);
    const released=await api.resources();assert.equal(released.objectReferences,baseline.objectReferences,'all Object references returned');assert.equal(released.liveObjects,baseline.liveObjects,'all Object slots returned');
  }
});
