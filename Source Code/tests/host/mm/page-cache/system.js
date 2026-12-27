const assert = require('node:assert/strict');
const {RunSession} = require('../../../../tools/run-channel');
const {runSpecialty} = require('../../../support/specialty');
const trim = require('../../../support/trim-cache');

const cases = ['restart', 'readers', 'small-reads', 'faults', 'allocation']
    .map(name => ({id:'memory.system-cache.' + name, name}));
runSpecialty({name:'system-cache', cases, async run(api) {
    const {check, command, channel} = api;
    const session = new RunSession(channel);
    await session.hello();
    const baseline = await api.resources();
    const fields = ['ticks','commands','inodes','blocks','bytes','hits','misses','bypasses','high','low','metadata','runs'];
    async function sample() {
        const words = (await command('mmtest-cache-stats')).trim().split(/\s+/).map(Number);
        assert.equal(words.length, fields.length);
        return Object.fromEntries(fields.map((name,i)=>[name,words[i]]));
    }
    async function launch() {
        const before = await sample();
        const r = await session.run('/boot/elf-independent.xqtb',['args']);
        assert.deepEqual([r.reason, r.code], [1,0]);
        await api.gone(r.pid);
        const after = await sample();
        return Object.fromEntries(fields.map(k=>[k, (after[k]-before[k]) >>> 0]));
    }
    await check('restart', async item => {
        item.cold = await launch();
        item.hot = await launch();
        assert(item.cold.bytes > 0 && item.cold.blocks > 0 && item.cold.high > 0);
        assert.equal(item.hot.bytes, 0);
        assert.equal(item.hot.blocks, 0);
        assert(item.cold.runs > 0 && item.cold.runs <= item.cold.blocks);
        assert.equal(item.hot.runs,0);
        assert(item.hot.hits > 0 && item.hot.misses === 0);
        assert(item.hot.inodes < item.cold.inodes && item.hot.commands < item.cold.commands);
    });
    for (let i = 1; i <= 3; ++i) {
        await check(cases[i].name, async () => {
            await trim(command);
            assert.equal((await command('mmtest-cache-read ' + (i+1))).trim(), '0');
        });
    }
    await check('allocation', async item => {
        for (const mode of [1,2]) {
            await trim(command);
            await command('mmtest-cache-deny ' + mode);
            try {
                const result = await launch();
                item[mode === 1 ? 'frame' : 'metadata'] = result;
                assert(result.bytes > 0 && result.bypasses > 0);
                assert.equal(result.high + result.low + result.metadata, 0);
            } finally { await command('mmtest-cache-deny 0'); }
        }
        await api.until(async () => {
            const state = await api.resources();
            return Object.keys(baseline).every(k => state[k] === baseline[k]);
        }, 'system cache resources restored');
    });
}});
