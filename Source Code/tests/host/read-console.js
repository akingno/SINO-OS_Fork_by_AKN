// Ordinary pvsh and gcmd. Only the private console observer and load driver
// are substituted. No physical memory inspection, including on the VBE path.
'use strict';
const assert=require('node:assert/strict');
const {createHash}=require('node:crypto');
const lines=Array.from({length:16384},(_,i)=>
    ((i%256===0?'match':'plain')+String(i).padStart(5,'0')).padEnd(63,'x')+'\n');
const data=Buffer.from(lines.join(''));
const matches=lines.filter(s=>s.startsWith('match')).join('');
const wc='16384 16384 1048576\n';
const commands=[
    ['wc rows',wc],['head -n 2 rows',lines.slice(0,2).join('')],
    ['tail -n 2 rows',lines.slice(-2).join('')],['cat rows|tail -n 2',lines.slice(-2).join('')],
    ['grep match rows',matches],['grep absent rows',''],['grep match rows|wc -c','4096\n'],
    ['grep match rows >saved',''],['cat saved',matches]
];
const loads=['idle','cpu','scan','writer','pipe'];
const fnv=text=>{let hash=2166136261;for(const byte of Buffer.from(text)) hash=Math.imul(hash^byte,16777619)>>>0;return hash;};
module.exports=function profile(pixel) {
    const prefix=pixel?'read.vbe.':'read.vga.';
    const cases=['filters',...loads,...(pixel?[]:['identity'])].map(c=>prefix+c);
    const entries=[{path:'/user/rows',data},{path:'/user/version',data:Buffer.from('A')}];
    async function run({report,check,log,type,key,until,sleep}) {
        await until(()=>log().includes('CONSOLE SHELL ready'),'profile prompt');
        await key('ctrl','y');
        await until(()=>log().includes('RP READY '),'profile calibration');
        const values=line=>line.trim().split(' ').slice(2).map(s=>parseInt(s,16));
        const [width,height,cycles,ticks]=values(log().match(/RP READY [0-9a-f ]+/)[0]);
        assert.deepEqual([width,height],pixel?[160,50]:[80,25]);
        assert(cycles>0 && ticks>=50);
        const ms=n=>Number((10*n*ticks/cycles).toFixed(4));
        report.measurements={width,height,cycles,ticks,cell:pixel?'8x16':'9x16 VGA',
            bytes:data.length,sha256:createHash('sha256').update(data).digest('hex')};
        let samples;
        async function command(cmd,expected,interrupt=false) {
            const at=log().length;
            const trace=()=>log().slice(at);
            await type(cmd+'\n');
            if(interrupt) { await sleep(350);await key('ctrl','c'); }
            await until(()=>/RP END [0-9a-f ]+\n/.test(trace()),cmd+' prompt',30000);
            const events=trace();
            const [elapsed,first,cancel,bytes,hash,lines,regions,frames,cells,free0,minFree,free1]=
                values(events.match(/RP END [0-9a-f ]+/)[0]);
            const keys=[...events.matchAll(/RP KEY ([0-9a-f]+)/g)].map(m=>ms(parseInt(m[1],16)));
            const row={cmd,ms:ms(elapsed),first:first?ms(first):null,cancel:cancel?ms(cancel):null,
                bytes,hash,lines,regions,frames,cells,estimatedDisplayBytes:pixel?cells*512:frames*width*height*2,
                free0,minFree,free1,keys};
            samples.push(row);
            assert(elapsed>0 && frames && regions===frames*Math.ceil(height/Math.floor(512/width)),cmd);
            if(interrupt) assert(cancel>0 && cancel<=elapsed,'foreground cancellation');
            if(expected!==undefined) {
                assert.equal(bytes,Buffer.byteLength(expected),cmd+' byte count');
                assert.equal(hash,fnv(expected),cmd+' output checksum');
            }
            return row;
        }
        await check(cases[0],async()=>{
            // One first observation followed by three repeats. Do not call
            // the first CLI run cold, since application images can be cached.
            samples=report.cases.at(-1).samples=[];
            await command('wc rows',wc);
            for(let i=0;i<3;i++) for(const [cmd,expected] of commands) await command(cmd,expected);
        });
        for(const [i,load] of loads.entries()) await check(cases[i+1],async()=>{
            const item=report.cases.at(-1);
            samples=item.samples=[];
            const pipe=load==='pipe';
            const at=log().length;
            const progress=()=>[...log().slice(at).matchAll(/RP PROGRESS ([0-9a-f]{8})/g)].map(m=>parseInt(m[1],16));
            if(i) {
                await command(pipe?'a send|a park &':'a '+load+' &');
                await until(()=>pipe?log().slice(at).includes('RP PARKED'):progress().length>0,load+' active');
            }
            for(let j=0;j<3;j++) {
                const sample=await command('wc rows',wc);
                assert(sample.keys.length,'preview timing');
            }
            if(i) {
                item.progress=progress();
                if(!pipe) assert(item.progress.at(-1)>item.progress[0],load+' made progress');
                await command('fg',undefined,true);
                await command('jobs','');
                const end=progress().length;
                await sleep(250);
                assert.equal(progress().length,end,'job stopped');
            }
        });
        // File lifetime is independent of display geometry. Cover it once.
        if (pixel) return;
        await check(cases.at(-1),async()=>{
            samples=report.cases.at(-1).samples=[];
            await command('a watch &');
            await until(()=>log().includes('RP PINNED'),'old version pinned');
            await command('a replace','');
            await until(()=>log().includes('RP PUBLISHED')&&log().includes('RP REOPENED'),'new version');
            await command('rm version');
            await until(()=>log().includes('RP UNLINKED'),'old and replaced handles still readable');
            await command('wc rows',wc);
        });
    }
    return {cases,entries,run,pixel};
};
