const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),zlib=require('node:zlib');
const {runSpecialty}=require('../../support/specialty');
const {RunSession}=require('../../../tools/run-channel');
const group=process.argv.splice(2,1)[0];assert(['memory','cleanup'].includes(group));
const names=group==='memory'?['read','dir']:['exit','cancel'];
runSpecialty({name:'ext2-c-'+group,cases:names.map(name=>({id:'ext2.c.'+group+'.'+name,name})),
 volumes(folder){if(process.env.SINO_EXT2_TEST_CANDIDATE==='1'){return[{file:require('../ext2-startup/fixture')(folder),ideIndex:1,readonly:false}];}const file=path.join(folder,'source-ext2.img');fs.writeFileSync(file,zlib.gunzipSync(fs.readFileSync(path.join(__dirname,'../../fixtures/ext2/ext2-4096.img.gz'))));return[{file,ideIndex:1,readonly:false,verifyUnchanged:true}];},
 async run(api){
  const pins={};for(const symbol of ['vfs_open_states','vfs_live_nodes','ext2_inode_pins','ext2_temporary_buffers','vfs_volume_claims'])pins[symbol]=await api.value(symbol);const mounts=(await api.memory(api.symbols.vfs_mount_references,8)).readBigUInt64LE();
  const base=await api.resources(),session=new RunSession(api.channel);await session.hello();const rights=141;
  async function idleProgress(){const before=(await api.memory(api.symbols.task_schedule_stats+28,4)).readUInt32LE();await new Promise(resolve=>setTimeout(resolve,100));const after=(await api.memory(api.symbols.task_schedule_stats+28,4)).readUInt32LE();assert(after>before,'idle HLT progresses');}
  async function run(mode,program='/boot/ext2qa.snx'){const r=await session.run(program,[mode],Buffer.alloc(0),{timeoutTicks:2000,rootRights:rights});assert.equal(r.reason,1);assert.equal(r.code,0,r.stderr.toString());assert.equal(r.stdout.toString(),'oom');return r;}
  for(const name of names)await api.check(name,async()=>{
   if(group==='memory'){
    for(const stage of ['anon','table']){
     const offset=api.guestLog().length;await run('c-'+name+'-'+stage);const log=api.guestLog().slice(offset);
     assert.equal((log.match(/MM PROBE injected stage=/g)||[]).length,1,'single failure');
     assert(log.includes('MM PROBE injected stage=0x0000000'+(stage==='anon'?3:2)));
     const output=log.match(/EXT2 C output page=0x([0-9a-f]+)/i),wait=log.match(/MEM request pid=.* domain=.* page=0x([0-9a-f]+)/i);
     assert(output&&wait,'output buffer and real memory wait addresses');
     assert.equal(parseInt(wait[1],16),parseInt(output[1],16),'injected memory wait targets output buffer page');
    }
    // Same bytes and filename from an ordinary writable inode must not arm injection.
    if(api.build.ext2Candidate){await api.native('brokerqa','ext2-copyqa','EXT2 COPYQA PASS');}else{await api.command('cp /boot/ext2qa.snx /home/user/ext2qa.snx');}
    const offset=api.guestLog().length;await run('c-'+name+'-anon','/home/user/ext2qa.snx');
    assert(!api.guestLog().slice(offset).includes('MM PROBE injected'),'untrusted same-name image');
   }else{
    const offset=api.guestLog().length,token=await session.start('/boot/ext2qa.snx',['c-'+name],Buffer.alloc(0),2000,rights);
    let succeeded=false;
    try{
     await api.until(()=>api.guestLog().slice(offset).includes('EXT2 C cleanup ready'),'cleanup ready');
     const match=api.guestLog().slice(offset).match(/EXT2 C tids ((?:[0-9a-f]{8} ){5})/);assert(match);const tids=match[1].trim().split(' ').map(t=>parseInt(t,16));
     await api.command('disktest 0 300');
     const layout=await api.memory(api.symbols.ext2_probe_thread_layout,40),v=Array.from({length:10},(_,i)=>layout.readUInt32LE(i*4));assert.equal(v[0],1);
     async function readThreads(){
      const pointers=await api.memory(v[2],v[3]*4),found=[];
      for(let i=0;i<v[3];++i){const ptr=pointers.readUInt32LE(i*4);if(!ptr)continue;const t=await api.memory(ptr,v[1]),tid=t.readUInt32LE(v[9]);
       for(let n=0;n<5;++n)if(tid===tids[n])found[n]={queue:t.readUInt32LE(v[6]),device:!!t[v[7]],state:t.readUInt32LE(v[8])};
      }
      return found;
     }
     async function topology(){
      const found=await readThreads();if(found.filter(Boolean).length!==5)return false;
      const readers=found.slice(0,4),device=readers.filter(t=>t.device&&t.state===3),locks=readers.filter(t=>!t.device&&t.state===3&&t.queue);
      return device.length===1&&locks.length===3&&locks.every(t=>t.queue===locks[0].queue)&&found[4].state===3&&found[4].queue&&found[4].queue!==locks[0].queue;
     }
     await api.until(topology,'one device reader, three node waiters, deep path waiting');
     assert(api.guestLog().slice(offset).includes('EXT2 C deep started'));
     const peer=await session.run('/boot/clitest.snx',['echo'],Buffer.from('peer-progress'),{timeoutTicks:100});assert.equal(peer.reason,1);assert.equal(peer.code,0);assert(peer.stdout.includes('peer-progress'));
     assert.equal(await session.poll(token),null,'completion cannot precede in-flight unwind');
     if(name==='cancel')await session.cancel(token);
     else await api.until(()=>api.guestLog().slice(offset).includes('EXT2 C normal exit'),'normal exit requested');
     assert.equal(await session.poll(token),null,'termination waits for the delayed device operation');
     await api.until(async()=>{
      const readers=(await readThreads()).slice(0,4),waiting=readers.filter(t=>t&&t.state===3);
      assert.equal(waiting.filter(t=>t.device).length,1,'device wait must still be active while checking lock cancellation');
      return waiting.length===1;
     },'termination immediately wakes node-lock waiters',1000);
     const afterPeer=await session.run('/boot/clitest.snx',['echo'],Buffer.from('after-termination'),{timeoutTicks:100});
     assert.equal(afterPeer.reason,1);assert.equal(afterPeer.code,0);assert.equal(afterPeer.stdout.toString(),'after-termination');
     await idleProgress();
     assert.equal(await session.poll(token),null,'completion remains pending during device wait');
     let result;await api.until(async()=>!!(result=await session.poll(token)),'completion after cleanup');
     assert.equal(result.reason,name==='exit'?1:3);if(name==='exit'){assert.equal(result.code,0);assert(api.guestLog().slice(offset).includes('EXT2 C normal exit'));}
     succeeded=true;
    }finally{try{await session.release(token);}catch(error){if(succeeded)throw error;}}
   }
  });
  await new RunSession(api.channel).hello();
  await api.until(async()=>await api.value('vfs_open_states')===pins.vfs_open_states&&await api.value('vfs_live_nodes')===pins.vfs_live_nodes,'ext2 references released');
  assert.equal(await api.value('ext2_inode_pins'),pins.ext2_inode_pins);assert.equal(await api.value('ext2_temporary_buffers'),pins.ext2_temporary_buffers);
  assert.equal((await api.memory(api.symbols.vfs_mount_references,8)).readBigUInt64LE(),mounts);assert.equal(await api.value('vfs_volume_claims'),pins.vfs_volume_claims);
  const end=await api.resources();assert.equal(end.objectReferences,base.objectReferences);assert.equal(end.liveObjects,base.liveObjects);
  if(group==='cleanup')await idleProgress();
 }
});
