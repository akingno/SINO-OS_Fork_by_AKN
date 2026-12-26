const assert = require('node:assert/strict');
const cases = ['mixed','io','birth','retirement','time','range'].map(name=>({name,id:'job.stop.'+name}));
require('../support/specialty').runSpecialty({
  name:'job-stop', cases,
  async run(api) {
    const {check,launch,command,until,guestLog,gone,stop,resources}=api;
    for (const {name} of cases) await check(name,async()=>{
      const baseline=await resources(), offset=guestLog().length;
      const log=()=>guestLog().slice(offset);
      const seen=marker=>until(()=>log().includes(marker),marker);
      const parked=count=>until(()=>log().split('PAUSE parked').length>count,'parked '+count);
      if (name==='retirement') {
        const pid=await launch('probe','/pause-time');
        await seen('PAUSE timer ready');
        await command('jobtest-stop '+pid+' 1');
        await parked(1);
        await stop(pid);
        const session=await launch('probe','/j17-hangup');
        await seen('PAUSE hangup PASS');
        await gone(session);
        const owner=await launch('probe','/j17-parked');
        await seen('PARKED RECLAIM READY');
        const free=Number((await command('mem')).match(/\/ (\d+) pages/)[1]);
        try {
          await command('mmtest-watermark '+(free+1)+' '+(free+256));
          await seen('PARKED RECLAIM PASS');
        } finally { await command('mmtest-watermark reset'); }
        await gone(owner);
      } else {
        if (name==='range') await command('mmtest-hold 1 2');
        const pid=await launch('probe','/pause-'+name);
        const pause=()=>command('jobtest-stop '+pid+' 1');
        const resume=()=>command('jobtest-stop '+pid+' 0');
        if (name==='birth') {
          await parked(2);
          assert(!log().includes('PAUSE born'));
          await resume();
          await seen('PAUSE born thread');
          await parked(3);
          assert(!log().includes('PAUSE born process'));
        } else if (name==='io') {
          await seen('PAUSE IO READY');
          await command('disktest 0 50');
          await command('probe-continue');
          await seen('ATA test delayed wait');
          await pause();
          await command('disktest 0 0');
          await parked(1);
          assert.match(await command('cat pause-file'),/saved/);
        } else if (name==='range') {
          await seen('MEM test transaction held');
          await pause();
          await command('mmtest-hold 0 0');
          await parked(1);
        } else {
          await seen(name==='time'?'PAUSE timer ready':'PAUSE mixed ready');
          await pause();
          await parked(name==='time'?1:3);
          assert(!log().includes(' returned'));
        }
        assert(!log().includes('PAUSE done'));
        await resume();
        await seen('PAUSE done');
        await gone(pid);
        if (name==='mixed') assert(log().includes('PAUSE reader returned'));
        if (name==='birth') assert(log().includes('PAUSE born process'));
        if (name==='io') await command('rm pause-file');
      }
      assert.deepEqual(await resources(),baseline,'all resources returned');
    });
  }
});
