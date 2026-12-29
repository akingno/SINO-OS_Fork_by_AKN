'use strict';
const assert=require('node:assert/strict'),path=require('node:path');
const {execFileSync}=require('node:child_process');
const {qemuPath}=require('../../tools/dev-run');
exports.names=['missing','small','boundary'];
exports.tests=({run,image})=>{
    const check=log=>{
        assert(log.includes('PAVONIS storage=ProbeReadOnly'));
        assert(log.includes('EXT2 data discovery disabled'));
        assert(log.includes('PCI IDE compatibility'));
    };
    return {
        missing:()=>run('missing','usb',[],'read-only',null,image,{observe({log}){
            check(log());assert(!log().includes('ATA slot='));
        }}),
        small:()=>run('small','usb',[[0,Buffer.alloc(1048576,90)]],'read-only',null,image,{observe({log}){
            check(log());assert(log().includes(' sectors=0x00000800'));assert(!log().includes('READ lba='));
        }}),
        boundary:()=>run('boundary','usb',[],'read-only',null,image,{
            prepare(cwd){
                const tool=(exe,args)=>execFileSync(path.join(path.dirname(qemuPath()),exe+'.exe'),args,{cwd,windowsHide:true});
                tool('qemu-img',['create','-f','qcow2','private.qcow2','512110190592']);
                const args=['-f','qcow2'];
                for(const [lba,value] of [[0,1],[1,2],[0xfffffff,3],[0x10000000,4],[1000215215,5]])
                    args.push('-c','write -P '+value+' '+lba*512+' 512');
                tool('qemu-io',[...args,'private.qcow2']);
            },
            drives:['-drive','file=private.qcow2,format=qcow2,if=none,id=fixture','-device','ide-hd,drive=fixture,bus=ide.0'],
            async observe({log,q}){
                check(log());
                assert(log().includes('PROBE range and readonly PASS'));
                assert(log().includes('PROBE reads PASS'));
                const sums=[...log().matchAll(/ fnv=(0x\w+)/g)].map(m=>+m[1]);
                const sum=b=>b.reduce((v,x)=>Math.imul(v^x,16777619)>>>0,2166136261);
                const pair=(x,y)=>Buffer.concat([Buffer.alloc(512,x),Buffer.alloc(512,y)]);
                assert.deepEqual(sums,[sum(pair(1,2)),sum(pair(3,4)),sum(Buffer.concat([Buffer.alloc(65024),Buffer.alloc(512,5)]))]);
                const {stats}=(await q.call('query-blockstats')).find(b=>b.device==='fixture');
                assert.equal(stats.wr_operations,0);assert.equal(stats.flush_operations,0);
            }
        })
    };
};
