const assert = require('node:assert/strict');
const {runSpecialty} = require('../support/specialty');
const {RunSession} = require('../../tools/run-channel');
const cases = ['sparse','copy','oom'].map(name => ({name,id:'memory.bss.'+name}));
const program = '/boot/memv2.snx';

runSpecialty({name:'bss',cases,async run(api) {
    const session = new RunSession(api.channel);
    await session.hello();
    for (const {name} of cases) await api.check(name, async () => {
        const base = await api.resources();
        const start = api.guestLog().length;
        const log = () => api.guestLog().slice(start);
        if (name === 'sparse') {
            const output = await api.command('run -s '+program+' bss-sparse');
            const pid = Number(output.match(/^Started user process (\d+)/)?.[1]);
            assert(pid,output);
            await api.until(()=>log().includes('BSS SPARSE READY'),'sparse sample');
            assert.match(log(),/Launch VMA coverage passed/);
            const used = base.freePages - (await api.resources()).freePages;
            assert(used>0 && used<64,'16 MiB image used '+used+' physical pages');
            await api.gone(pid);
            assert.doesNotMatch(log(),/SELFTEST FAIL|USER crash/);
        } else if (name === 'copy') {
            const r = await session.run(program,['bss-copy']);
            assert.deepEqual([r.reason,r.code],[1,0]);
        } else {
            const retry = await session.run(program,['bss-retry']);
            assert.deepEqual([retry.reason,retry.code],[1,0]);
            assert.match(log(),/injected stage=0x0000000C[\s\S]*USER BSS data page OOM[\s\S]*MEM request/);
            const offset = api.guestLog().length;
            const hard = await session.run(program,['bss-hard']);
            assert.deepEqual([hard.reason,hard.vector,hard.detail],[2,14,1]);
            assert.equal((api.guestLog().slice(offset).match(/injected stage=0x0000000C/g)||[]).length,5);
        }
        await api.until(async()=>JSON.stringify(await api.resources())===JSON.stringify(base),'BSS cleanup');
    });
}});
