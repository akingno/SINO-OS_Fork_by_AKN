// Real ext2 data volume. Count content sectors separately from index traffic.
'use strict';
const assert=require('node:assert/strict');
const path=require('node:path');
const {generate}=require('../../../../tools/ext2-image');
const {runSpecialty}=require('../../../support/specialty');
const trim=require('../../../support/trim-cache');
const page=4096,span=2*1024*1024;
const data=Buffer.alloc(8*span),hot=Buffer.alloc(page,0xa7);
for(let i=0;i<data.length;++i) data[i]=(i*37+(i>>>12)*11+(i>>>20))&255;
const cases=['prefix','scatter','retention'].map(name=>({name,id:'memory.read-patterns.'+name}));
let imageHash;
function volumes(folder) {
    const file=path.join(folder,'patterns.img');
    generate({output:file,capacityBytes:32*1024*1024,entries:[
        {path:'/user/scan.bin',data},{path:'/user/hot.bin',data:hot}]});
    imageHash=require('../../../../tools/hash-file')(file);
    return [{file,ideIndex:1,readonly:false}];
}
function hash(input) {
    let value=2166136261;
    for(const byte of input) value=Math.imul(value^byte,16777619)>>>0;
    return value;
}
runSpecialty({name:'read-patterns',memoryMiB:4096,cases,volumes,async run({check,command,resources}) {
    const baseline=await resources();
    assert.equal(Number((await command('ata-groups')).trim().split(/\s+/)[1]),16);
    async function sample(mode,chunk,expected,bytes,hits) {
        const words=(await command('mmtest-cache-scan '+chunk+' '+mode)).trim().split(/\s+/).map(Number);
        assert.equal(words.length,21);
        const [error,lo,hi,hz,commands,content,actual,pages,,checksum,block,sectors,,sleeps,reads,meta]=words;
        assert.equal(error,0,'read_benchmark.inc line');
        assert.equal(block,1024);
        assert.equal(checksum,hash(expected));
        assert.equal(actual,hits);
        assert.equal(content,bytes);
        assert.equal(commands,reads+meta);
        assert.equal(sectors*512,content+meta*block);
        const ms=10*(hi*2**32+lo)/hz;
        assert(Number.isFinite(ms)&&ms>0 && pages<=1024);
        return {ms,commands,content,hits,pages,sleeps,metadata:meta*block,consumed:expected.length,
                amplification:content/expected.length};
    }
    for(const c of cases) await check(c.name,async item=>{
        item.imageHash=imageHash;
        item.samples=[];
        for(let trial=0;trial<3;++trial) {
            await trim(command);
            await command('mmtest-cache-window 1024');
            try {
                if(c.name==='prefix') item.samples.push(await sample(2,0,data.subarray(0,512),page,0));
                if(c.name==='scatter') {
                    const parts=Array.from({length:64},(_,i)=>{
                        const off=((i*1597+17)%4096)*page;
                        return data.subarray(off,off+512);
                    });
                    item.samples.push(await sample(3,0,Buffer.concat(parts),64*page,0));
                }
                if(c.name==='retention') {
                    const cold=await sample(4,0,hot,page,0),before=await sample(4,0,hot,0,1);
                    const scan={ms:0,content:0,consumed:0,metadata:0,commands:0,sleeps:0};
                    for(let i=0;i<8;++i) {
                        const part=await sample(0,i,data.subarray(i*span,(i+1)*span),span,0);
                        for(const key of Object.keys(scan)) scan[key]+=part[key];
                    }
                    const after=await sample(4,0,hot,0,1);
                    item.samples.push({cold,before,scan,after});
                }
            } finally {
                await trim(command);
                await command('mmtest-cache-window 0');
            }
        }
        const end=await resources();
        for(const key of Object.keys(baseline)) assert.equal(end[key],baseline[key],key);
    });
}});
