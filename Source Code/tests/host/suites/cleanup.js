const assert = require('node:assert/strict');
const cases = require('../../support/cleanup-cases.json');
async function run(api) {
    const {check,command,resources,guestLog,gone,until,memory,symbols,value} = api;
    const tail=['invalidated','lowTurns','highTurns','globalTurns','transactionsDone','cleanupRounds','destroyedPages','releasedLow','releasedHigh','highWhileLow','gateBlocks','cleanupFinished','cleanupAborted','maxWorkStreak','workStreak'];
    const header = require('node:fs').readFileSync(require('node:path').join(__dirname, '../../../src32/mm/maintenance.h'), 'utf8');
    assert(header.includes('sizeof(MaintenanceStats) == 164'), 'cleanup inspection layout');
    async function stats() {
        const bytes=await memory(symbols.memory_maintenance_stats,164);
        return {maxUnits:bytes.readUInt32LE(8),...Object.fromEntries(tail.map((name,i)=>[name,bytes.readUInt32LE((26+i)*4)]))};
    }
    async function start(args,strict=true) {
        const out=await command('run '+(strict?'-s ':'')+'/boot/reclaim.xqtb '+args);
        const pid=Number(out.match(/^Started user process (\d+)\n$/)?.[1]);assert(pid,out);return pid;
    }
    const log=offset=>guestLog().slice(offset);
    async function pressure() {
        // Target anonymous purge, not eviction of the executable just loaded.
        await require('../../support/trim-cache')(command);
        const total=Number((await command('mem')).match(/\/ (\d+) pages/)?.[1]);assert(total);
        assert.equal(await command('mmtest-watermark 0 '+(total+1)),'1\n');
    }
    async function settled(baseline) {await until(async()=>JSON.stringify(await resources())===JSON.stringify(baseline),'all owned resources returned');}
    async function byteAt(pd,va) {
        const pde=(await memory(pd+Math.floor(va/4194304)*4,4)).readUInt32LE();assert(pde&1);
        const pte=(await memory(((pde&0xfffff000)>>>0)+Math.floor(va%4194304/4096)*4,4)).readUInt32LE();assert(pte&1);
        return (await memory(((pte&0xfffff000)>>>0)+(va%4096),1))[0];
    }
    for(const item of cases) await check(item.name,async()=>{
        if(item.name==='disk-wait') {
            const outer=await resources(),offset=guestLog().length;
            const pid=await start('cleanup-wait-parent',false);
            let victim;
            try {
                await until(()=>/CLEANUP WAIT CHILD (\d+)/.test(log(offset)),'child identity');
                const child=Number(log(offset).match(/CLEANUP WAIT CHILD (\d+)/)[1]);
                assert.equal(await command('mmtest-cleanup-wait '+child),'');
                await until(()=>log(offset).includes('CLEANUP DISK WAIT'),'worker waits for disk');
                await command('kill '+child);
                const idle=async()=>(await memory(symbols.task_schedule_stats+7*4,4)).readUInt32LE();
                const before=await idle();
                await until(async()=>await idle()>before+3,'parked cleanup permits HLT');
                const rounds=(await stats()).cleanupRounds,at=await value('ticks');
                await until(async()=>((await value('ticks')-at)>>>0)>=12,'bounded idle observation');
                assert.equal((await stats()).cleanupRounds,rounds,'waiting process is absent from runnable cleanup');
                assert(!log(offset).includes('CLEANUP WAIT PUBLISHED'),'no premature completion');
                victim=await start('hold-large');
                await until(()=>log(offset).includes('RECLAIM HOLD READY'),'memory victim resident');
                await require('../../support/trim-cache')(command);
                const free=await value('free_pages');
                await command('mmtest-watermark '+(free+1)+' '+(free+2));
                await until(()=>new RegExp('MEM reclaim pid=(?:0x)?0*'+victim.toString(16)+'\\b','i').test(log(offset)),
                    'memory victim selected while disk cleanup is parked');
                await command('mmtest-watermark reset');
                assert(!log(offset).includes('CLEANUP WAIT PUBLISHED'),'disk fence still gates completion');
                await command('mmtest-cleanup-wait 0');
                await until(()=>log(offset).includes('CLEANUP WAIT PUBLISHED'),'completion after disk reclaim');
                assert(log(offset).indexOf('CLEANUP DISK DONE')<log(offset).indexOf('CLEANUP WAIT PUBLISHED'));
                await gone(pid);
            } finally {
                await command('mmtest-watermark reset'); await command('mmtest-cleanup-wait 0');
                if(victim) { await command('kill '+victim,[0,1]); }
                await command('kill '+pid,[0,1]);
            }
            await settled(outer); return;
        }
        const outer=await resources(), spinOut=await command('run -s /boot/spin.xqtb');
        const spin=Number(spinOut.match(/^Started user process (\d+)\n$/)?.[1]);assert(spin,spinOut);
        const baseline=await resources(),before=await stats(),switches=await value('process_switches');
        try {
            if(item.name==='completion') {
                const offset=guestLog().length,pid=await start('cleanup-dense-parent',false);
                await until(()=>log(offset).includes('CLEANUP PARENT PASS'),'completion after nested cleanup');await gone(pid);
                const after=await stats();
                assert(after.cleanupRounds-before.cleanupRounds>8,'dense and sparse teardown spans batches');
                assert(after.destroyedPages-before.destroyedPages>4096,'resident PTEs released through shared cursor');
                await settled(baseline);
            } else if(item.name==='gate') {
                for(const variant of ['gate','timeout']) {
                    const offset=guestLog().length,pid=await start('cleanup-'+variant+'-parent',false);
                    await until(()=>log(offset).includes('CLEANUP GATE READY'),'live owner waiting');
                    const pd=parseInt(log(offset).match(/MM CLEANUP pd=(?:0x)?([0-9a-f]+)/i)?.[1],16);
                    const va=Number(log(offset).match(/CLEANUP OUTPUT (\d+)/)?.[1]);assert(pd&&va,'read-only output inspection');
                    await command('mmtest-hold 2 2'); await pressure();
                    await until(()=>log(offset).includes('MEM test transaction held pid='),'commit held'); const heldAt=await value('ticks');
                    // The transaction is now pinned by mmtest-hold. Restore cache
                    // admission before the independent writer creates its feed.
                    await command('mmtest-watermark reset');
                    await command('echo ready > /home/user/.cleanup-feed');
                    await until(()=>log(offset).includes('CLEANUP FEED'),'another address space feeds input');
                    assert(!log(offset).includes('MEM purge pid='),'owner still gated at observation');
                    assert.equal(await byteAt(pd,va),0x7c,'no gated copy into user output');
                    if(variant==='timeout') await until(async()=>((await value('ticks')-heldAt)>>>0)>=110,'wait deadline behind gate');
                    await command('mmtest-hold 0 0');
                    await until(()=>log(offset).includes('CLEANUP PARENT PASS'),'original wait resumes after commit');await gone(pid);
                    await command('rm /home/user/.cleanup-feed');await settled(baseline);
                }
                const after=await stats();assert(after.gateBlocks>before.gateBlocks,'frozen waiters use gate queue');
                assert(after.transactionsDone>=before.transactionsDone+2,'both live transactions publish');
            } else {
                for(const phase of ['prepare','commit']) {
                    const offset=guestLog().length,pid=await start('cleanup-hold');
                    await until(()=>log(offset).includes('CLEANUP CANCEL READY'),'cancelable cache ready');await command('mmtest-hold 2 '+(phase==='prepare'?1:2));await pressure();
                    await until(()=>log(offset).includes('MEM test transaction held pid='),'cancel in '+phase);
                    assert(!log(offset).includes('MEM purge pid='),'cancel before transaction publishes');
                    await command('kill '+pid);await command('mmtest-watermark reset');await gone(pid);await settled(baseline);
                }
                assert((await stats()).cleanupFinished>=before.cleanupFinished+2,'exit adopts both transaction states');
            }
            assert((await stats()).maxUnits<=256,'all maintenance shares round budget');
            assert(await value('process_switches')>switches,'other address spaces make progress');
        } finally {await command('mmtest-hold 0 0');await command('mmtest-watermark reset');await command('kill '+spin);await gone(spin);}
        await settled(outer);
    });
}
module.exports={run};
