const assert = require('node:assert/strict');
const {runSpecialty} = require('../../../support/specialty');
const cases = ['handles','truncate','names','stage','reuse','fault','interleaving']
    .map(name => ({id:'memory.writable-cache.' + name, name}));

runSpecialty({name:'writable-cache', cases, async run(api) {
    const baseline = await api.resources();
    for (const [i,c] of cases.entries()) {
        await api.check(c.name, async item => {
            // resources() drains the cache before the first case and after each case.
            const words = (await api.command('mmtest-cache-write ' + (i+1))).trim().split(/\s+/).map(Number);
            assert.equal(words.shift(), 0, 'writable_read_test.inc line (actual number)');
            if (!i) {
                assert.equal(words.length,24);
                [item.blockSize,item.pages,item.capacity] = words.splice(0,3);
                assert([1024,2048,4096].includes(item.blockSize));
                assert(item.pages && item.pages <= Math.min(64,item.capacity/2));
                const fields = ['commands','blocks','bytes','hits','bypasses','checksum','runs'];
                for (const phase of ['cold','hot','reopen']) {
                    const sample = item[phase] = Object.fromEntries(fields.map(k=>[k,words.shift()]));
                    assert.equal(sample.bypasses,0);
                    assert.equal(sample.checksum,item.cold.checksum);
                    assert.equal(sample.bytes,phase === 'cold' ? item.pages*4096 : 0);
                    assert.equal(sample.blocks,sample.bytes/item.blockSize);
                    assert.equal(sample.runs,phase === 'cold' ? item.pages : 0);
                    if (phase !== 'cold') { assert.equal(sample.hits,item.pages); }
                }
                assert(item.cold.commands > item.hot.commands);
            } else { assert.equal(words.length,0); }
            await api.until(async () => {
                const state = await api.resources();
                return Object.keys(baseline).every(k=>state[k] === baseline[k]);
            },'private file and cache resources returned');
        });
    }
}});
