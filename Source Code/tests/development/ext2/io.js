const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),zlib=require('node:zlib');
const {runSpecialty}=require('../../support/specialty'),{RunSession}=require('../../../tools/run-channel');
const fixtures=path.join(__dirname,'../../fixtures/ext2'),text=fs.readFileSync(path.join(fixtures,'ext2-4096-blocks.txt'),'utf8').trim().split(/\r?\n/);
assert.equal(text[0],'continuous');assert.equal(text[2],'indexed');const fileBlocks=text[1].trim().split(/\s+/).map(Number),dirBlocks=text[3].trim().split(/\s+/).map(Number);
const bytes=zlib.gunzipSync(fs.readFileSync(path.join(fixtures,'ext2-4096.img.gz')));
function fnv(b,h=2166136261){for(const v of b)h=Math.imul(h^v,16777619)>>>0;return h;}
let count=0,sum=0,xor=0;const block=bytes.subarray(dirBlocks[1]*4096,(dirBlocks[1]+1)*4096);
for(let at=0;at<4096;){const inode=block.readUInt32LE(at),len=block.readUInt16LE(at+4),n=block[at+6],kind=block[at+7];assert(len>=8&&at+len<=4096);if(inode){const tail=Buffer.alloc(9);tail[0]=kind;tail.writeBigUInt64LE(BigInt(inode),1);const h=fnv(tail,fnv(block.subarray(at+8,at+8+n)));++count;sum=(sum+h)>>>0;xor=(xor^h)>>>0;}at+=len;}
runSpecialty({name:'ext2-c-io',cases:['file','dir'].map(name=>({id:'ext2.c.io.'+name,name})),
 volumes(folder){if(process.env.SINO_EXT2_TEST_CANDIDATE==='1'){return[{file:require('../ext2-startup/fixture')(folder),ideIndex:1,readonly:false,faultSectors:[fileBlocks[0]*8+1,dirBlocks[2]*8]}];}const file=path.join(folder,'source-ext2.img');fs.writeFileSync(file,bytes);return[{file,ideIndex:1,readonly:false,verifyUnchanged:true,faultSectors:[fileBlocks[0]*8+1,dirBlocks[2]*8]}];},
 async run(api){const pins={};for(const symbol of ['vfs_open_states','vfs_live_nodes','ext2_inode_pins','ext2_temporary_buffers'])pins[symbol]=await api.value(symbol);const base=await api.resources(),session=new RunSession(api.channel);await session.hello();
  for(const name of ['file','dir'])await api.check(name,async()=>{
   const before=(await api.memory(api.symbols.disk_wait_stats,16)).readUInt32LE(12);
   const r=await session.run('/boot/ext2qa.snx',['c-io-'+name],Buffer.alloc(0),{rootRights:141,timeoutTicks:2000});assert.equal(r.reason,1);assert.equal(r.code,0,r.stderr.toString());
   if(name==='file')assert(r.stdout.equals(bytes.subarray(fileBlocks[0]*4096,fileBlocks[0]*4096+512)),'exact confirmed file prefix');
   else{assert.equal(r.stdout.length,20);assert.deepEqual([0,4,8].map(n=>r.stdout.readUInt32LE(n)),[count,sum,xor]);assert.equal(r.stdout.readBigUInt64LE(12),8192n);}
   assert((await api.memory(api.symbols.disk_wait_stats,16)).readUInt32LE(12)>=before+2,'two real ATA failures');
   assert(!api.guestLog().includes('ATA channel stopped'),'reset recovers channel');
  });
  await new RunSession(api.channel).hello();await api.until(async()=>await api.value('vfs_open_states')===pins.vfs_open_states&&await api.value('vfs_live_nodes')===pins.vfs_live_nodes,'IO resources released');
  for(const symbol of ['ext2_temporary_buffers','ext2_inode_pins'])assert.equal(await api.value(symbol),pins[symbol]);
  const end=await api.resources();assert.equal(end.objectReferences,base.objectReferences);assert.equal(end.liveObjects,base.liveObjects);
 }
});
