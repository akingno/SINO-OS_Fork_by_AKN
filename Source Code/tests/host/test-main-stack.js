const assert = require('node:assert/strict');
const {runSpecialty} = require('../support/specialty');
const {RunSession} = require('../../tools/run-channel');
const cases = ['vector','overflow','recycle'].map(name => ({name,id:'memory.main-stack.'+name}));

runSpecialty({name:'main-stack',cases,async run(api) {
    for (const {name} of cases) await api.check(name, async () => {
        const base = await api.resources();
        const restored = async () => assert.deepEqual(await api.resources(),base);
        if (name === 'vector') {
            const offset = api.guestLog().length;
            const pid = await api.launch('probe','/stack-main');
            await api.gone(pid);
            assert.match(api.guestLog().slice(offset),/MAIN VECTOR PASS/);
        } else if (name === 'overflow') {
            const session = new RunSession(api.channel);
            await session.hello();
            const peer = await api.launch('spin');
            try {
                const r = await session.run('/boot/probe.snx',['/cr-main']);
                assert.deepEqual([r.reason,r.vector,r.detail],[2,14,2]);
                assert((await api.processes()).some(p => p.pid===peer));
            } finally { await api.stop(peer); }
        } else {
            for (let i=0;i<12;i++) {
                await api.native('probe','/stack-deep','MAIN DEEP PASS');
                await restored();
            }
        }
        await restored();
    });
}});
