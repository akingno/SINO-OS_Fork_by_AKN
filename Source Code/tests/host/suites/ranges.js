const assert=require('node:assert/strict');
const cases=require('../../support/range-cases.json');
async function run(api) {
 const {check,command,resources,guestLog,until,gone,memory,symbols,value}=api;
 async function stats(){const b=await memory(symbols.memory_maintenance_stats,164);return {max:b.readUInt32LE(8),rollback:b.readUInt32LE((15+8)*4),gates:b.readUInt32LE(36*4),done:b.readUInt32LE(37*4)};}
 async function start(mode,strict=true){const out=await command('run '+(strict?'-s ':'')+'/boot/reclaim.xqtb '+mode);const pid=Number(out.match(/^Started user process (\d+)\n$/)?.[1]);assert(pid,out);return pid;}
 async function settled(base){await until(async()=>JSON.stringify(await resources())===JSON.stringify(base),'every resource returned');}
 async function byteAt(pd,va){const de=(await memory(pd+Math.floor(va/4194304)*4,4)).readUInt32LE();assert(de&1);const te=(await memory(((de&0xfffff000)>>>0)+Math.floor(va%4194304/4096)*4,4)).readUInt32LE();assert(te&1);return (await memory(((te&0xfffff000)>>>0)+va%4096,1))[0];}
 for(const item of cases)await check(item.name,async()=>{
  const baseline=await resources(),before=await stats();
  const spinOut=await command('run -s /boot/spin.xqtb'),spin=Number(spinOut.match(/^Started user process (\d+)\n$/)?.[1]);assert(spin);
  const liveBase=await resources(),switches=await value('process_switches');
  try{
   if(item.name==='live'){
    for(const mode of ['gate','timeout']){
     await command('mmtest-hold 1 2');
     const offset=guestLog().length,pid=await start('range-'+mode+'-parent',false),log=()=>guestLog().slice(offset);
     await until(()=>log().includes('RANGE READY'),'live range owner');
     const pd=parseInt(log().match(/MM RANGE pd=(?:0x)?([0-9a-f]+)/i)?.[1],16),va=Number(log().match(/RANGE OUTPUT (\d+)/)?.[1]);assert(pd&&va);
     await until(()=>log().includes('MEM test transaction held pid='),'range commit held'); const heldAt=await value('ticks');
     await command('echo ready > /home/user/.range-feed');await until(()=>log().includes('RANGE FED'),'another address space notifies');
     assert(!log().includes('RANGE GATE PASS'),'no result while gated');assert.equal(await byteAt(pd,va),0x7c,'no gated user copy');
     if(mode==='timeout') await until(async()=>((await value('ticks')-heldAt)>>>0)>=110,'deadline expires behind gate');
     await command('mmtest-hold 0 0');
     await until(()=>log().includes('RANGE PARENT PASS'),'read resumes after committed metadata');await gone(pid);await command('rm /home/user/.range-feed');await settled(liveBase);
    }
    assert((await stats()).gates>before.gates,'gate membership observed');
   }else{
    const offset=guestLog().length,pid=await start('range-rollback');await until(()=>guestLog().slice(offset).includes('RANGE ROLLBACK PASS'),'failed preparation preserves data and flags');await gone(pid);await settled(liveBase);
    assert((await stats()).rollback>before.rollback,'temporary ownership rollback is budgeted');
    for(const [mode,phase]of [['range-cancel','prepare'],['range-unmap','commit'],['range-metadata','metadata']]){
     const offset=guestLog().length,pid=await start(mode),log=()=>guestLog().slice(offset);// Constructing 512 alternating fragments under a competing CPU thread is setup,
     // not the transaction under test; exact CPU charging can require over 15 seconds.
     await until(()=>log().includes('RANGE READY'),'cancelable range ready',40000);
     await command('mmtest-hold 1 '+({prepare:1,commit:2,metadata:3}[phase]));
     const operation=()=>log().slice(log().indexOf('RANGE READY'));
     await until(()=>operation().includes('MEM test transaction held pid='),'exit during '+phase);
     assert(!log().includes('RANGE PASS') && !operation().includes('MEM range done pid='),'transaction remains unfinished');await command('kill '+pid);await gone(pid);await settled(liveBase);
    }
    assert((await stats()).done>=before.done+4,'all exits finish through the common cleanup');
   }
   assert((await stats()).max<=256,'one shared maintenance budget');assert(await value('process_switches')>switches,'unrelated runnable address space progresses');
  }finally{await command('mmtest-hold 0 0');await command('kill '+spin);await gone(spin);}
  await settled(baseline);
 });
}
module.exports={run};
