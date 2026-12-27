const assert = require('node:assert/strict');
const {isDeepStrictEqual} = require('node:util');
const {runSpecialty} = require('../support/specialty');
const {RunSession} = require('../../tools/run-channel');
const image = '/boot/imageprobe.xqtb';
const file = name => '/boot/elf-' + name + '.xqtb';

// One private VM and transport. Each case must return to the same baseline.
const tests = {
    async 'load.reject'({reject}) {
        // process exercises the independent executable and its bad ABI copy.
        for (const name of ['other','short','linux']) await reject(name,-1);
    },
    async 'load.rollback'({reject}) {
        for (const mode of ['table','map0','map1','map2','map3','vma0','vma1','vma2','vma3','vma4','vma5'])
            await reject('data',-2,mode);
    },
    async 'load.segments'({run}) {
        await run(file('large'),[],[1,0],{prepareMs:90000,timeoutTicks:9000});
    },
    async 'load.huge'({run}) {
        await run(file('huge'),[],[1,0]);
    },
    async 'load.permissions'({run}) {
        for (const name of ['text','ro']) await run(file(name),[],[2,14]);
    },
    async 'bss.copy'({run}) {
        await run(image,['bss-copy'],[1,0]);
    },
    async 'bss.oom'({run,api}) {
        const start = api.guestLog().length;
        await run(image,['bss-retry'],[1,0]);
        assert.match(api.guestLog().slice(start),/injected stage=0x0000000C[\s\S]*USER BSS data page OOM[\s\S]*MEM request/);
        const offset = api.guestLog().length;
        await run(image,['bss-hard'],[2,14,1]);
        assert.equal((api.guestLog().slice(offset).match(/injected stage=0x0000000C/g)||[]).length,5);
    },
    async 'stack.vector'({api,clean}) {
        // The vector child already recurses through 128 pages. Repeat it for reuse.
        for (let i=0;i<3;i++) {
            const offset = api.guestLog().length;
            await api.gone(await api.launch('probe','/stack-main'));
            assert.match(api.guestLog().slice(offset),/MAIN VECTOR PASS/);
            await clean();
        }
    },
    async 'stack.overflow'({api,session}) {
        const peer = await api.launch('spin');
        try {
            const r = await session.run('/boot/probe.xqtb',['/cr-main']);
            assert.deepEqual([r.reason,r.vector,r.detail],[2,14,2]);
            assert((await api.processes()).some(p => p.pid===peer));
        } finally { await api.stop(peer); }
    },
    'shell.shadow': ({shell}) => shell('shadow',2),
    'shell.hello': ({shell}) => shell('hello',0)
};
const cases = Object.keys(tests).map(name => ({name,id:'xqtb.'+name}));
runSpecialty({name:'xqtb-system',cases,async run(api) {
    const session = new RunSession(api.channel);
    await session.hello();
    const base = await api.resources();
    async function clean() {
        await api.until(async()=>!(await api.processes()).length &&
            isDeepStrictEqual(await api.resources(),base),'process and resource cleanup');
    }
    async function reject(name,status,mode='') {
        await assert.rejects(session.start(file(name),mode?[mode]:[]),e=>e.guestStatus===status,name+' '+mode);
        await clean();
    }
    async function run(path,args,expected,options) {
        const r = await session.run(path,args,Buffer.alloc(0),options);
        const actual = r.reason===1 ? [r.reason,r.code] : [r.reason,r.vector,r.detail];
        assert.deepEqual(actual.slice(0,expected.length),expected,path+' '+args.join(' '));
    }
    async function shell(name,faults) {
        const offset = api.guestLog().length;
        const before = await api.value('process_faults');
        await api.launch('brokerqa','elf-'+name);
        await api.until(()=>api.guestLog().slice(offset).includes('ELF SHELL PASS'),name,60000);
        assert.equal(await api.value('process_faults')-before,faults);
    }
    for (const {name} of cases) await api.check(name,async()=>{
        await tests[name]({api,session,clean,reject,run,shell});
        await clean();
    });
}});
