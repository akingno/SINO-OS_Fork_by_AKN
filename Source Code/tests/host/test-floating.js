const assert = require('node:assert/strict');
const {runSpecialty} = require('../support/specialty');
const cases = ['parallel','resume','clean','defaults','divide','sse','cancel']
    .map(name=>({id:'task.x87.'+name,name}));
async function run({check,command,resources,guestLog,until,gone}) {
    async function start(arg, app='probe', strict=false) {
        const out=await command('run '+(strict?'-s ':'')+'/boot/'+app+'.snx '+arg);
        const pid=Number(out.match(/^Started user process (\d+)/)?.[1]);
        assert(pid,out);
        return pid;
    }
    for(const {name} of cases) await check(name,async()=>{
        const base=await resources(), offset=guestLog().length;
        const log=()=>guestLog().slice(offset);
        async function finish(pid,mode) {
            await gone(pid);
            assert(log().includes('FP PASS '+mode),log());
        }
        if(name==='parallel') {
            const a=await start('/fp-a'), b=await start('/fp-other');
            await finish(a,'a'); await finish(b,'other');
        } else if(name==='clean'||name==='defaults') {
            if(name==='clean') await finish(await start('/fp-dirty'),'dirty');
            await finish(await start('/fp-'+name),name);
        } else if(name==='divide'||name==='sse') {
            const peer=await start('/fp-peer');
            await gone(name==='divide'?await start('/fp-divide'):await start('sse','udfault'));
            if(name==='divide') assert(log().includes('FP infinity'));
            assert(log().includes(' vector=0x000000'+(name==='divide'?'10':'06')),log());
            await finish(peer,'peer');
        } else {
            const peer=await start('/fp-peer');
            if(name==='cancel') {
                await gone(await start('/j17-cancel'));
                assert(log().includes('JOB PASS cancel'),log());
            } else {
                const victim=await start('/fp-victim','probe',true);
                await until(()=>log().includes('FP victim ready'),'live x87 victim');
                const free=Number((await command('mem')).match(/\/ (\d+) pages/)?.[1]);
                assert(free);
                try {
                    await command('mmtest-watermark '+(free+1)+' '+(free+1));
                    await gone(victim);
                } finally { await command('mmtest-watermark reset'); }
            }
            await finish(peer,'peer');
        }
        await until(async()=>JSON.stringify(await resources())===JSON.stringify(base),'x87 resources');
    });
}
runSpecialty({name:'floating',cases,run});
