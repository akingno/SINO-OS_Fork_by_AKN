const assert = require('node:assert/strict');
const path = require('node:path');
const {execute} = require('../../../support/specialty');
const trim = require('../../../support/trim-cache');
const {RunSession} = require('../../../../tools/run-channel');

const fields = ('free lowFree highFree lowLimit low lowIdle lowHeld highLimit high highIdle highHeld ' +
    'meta turns deferred releasedLow releasedHigh metadata admissions maxUnits slots cold hot').split(' ');
const cases = ['fallback','low-only','metadata','priority','budget','admission']
    .map(name => ({id:'memory.cache-pressure.' + name, name}));

async function runCase(api, item) {
    const {command, guestLog, until, gone} = api;
    async function stats() {
        const values = (await command('mmtest-cache-pressure')).trim().split(/\s+/).map(Number);
        assert.equal(values.length, fields.length);
        const s = Object.fromEntries(fields.map((k,i)=>[k,values[i]]));
        assert.equal(s.free, s.lowFree + s.highFree);
        assert.equal(s.low, s.lowIdle + s.lowHeld);
        assert.equal(s.high, s.highIdle + s.highHeld);
        assert.equal(s.highIdle, s.cold + s.hot);
        assert(s.low <= s.lowLimit && s.high <= s.highLimit && s.maxUnits <= 256);
        return s;
    }
    async function fill(count) {
        for (let i = 0; i < count; i += 64) {
            await command('mmtest-cache-fill ' + Math.min(64, count-i));
        }
    }
    async function launch(mode, marker) {
        const offset = guestLog().length;
        const output = await command('run -s /boot/reclaim.xqtb ' + mode);
        const pid = Number(output.match(/^Started user process (\d+)/)?.[1]);
        assert(pid, output);
        await until(() => {
            const log = guestLog().slice(offset);
            assert.doesNotMatch(log, /RECLAIM SELFTEST FAIL/);
            return log.includes(marker);
        }, marker);
        return pid;
    }
    await trim(command);
    const start = await stats();
    const mark = guestLog().length;
    async function recover(condition) {
        await until(async () => condition(await stats()), 'cache recovery');
        item.after = await stats();
        await command('mmtest-watermark reset');
    }
    switch (item.name) {
    case 'fallback':
    case 'low-only': {
        const fallback = item.name === 'fallback';
        if (fallback) { assert(start.highLimit > 0 && start.highLimit < start.lowLimit); }
        else { assert.equal(start.highLimit, 0); }
        const lowPages = fallback ? 16 : 128, release = fallback ? 4 : 8;
        await fill(start.highLimit + lowPages);
        const s = item.before = await stats();
        assert.equal(s.high, start.highLimit);
        assert.equal(s.low, lowPages);
        const limit = s.lowFree + release - 1;
        await command('mmtest-watermark 0 ' + limit + ' 0 0');
        await recover(a => a.lowFree > limit);
        assert.equal(item.after.high, s.high);
        assert.equal(item.after.low, lowPages - release);
        if (!fallback) {
            await trim(command);
            await fill(64);
            const edge = await stats();
            await command('mmtest-watermark 0 ' + (edge.lowFree-1) + ' 0 0');
            await fill(32);
            const replaced = await stats();
            assert.equal(replaced.low,64);
            assert.equal(replaced.free,edge.free);
            await command('mmtest-watermark reset');
        }
        await gone(await launch('cache-admit', 'CACHE ADMITTED PASS'));
        break;
    }
    case 'metadata': {
        await fill(160);
        const s = item.before = await stats();
        assert(s.meta >= 3 && !s.low);
        await command('mmtest-watermark 0 ' + s.lowFree + ' 0 0');
        await recover(a => a.lowFree > s.lowFree);
        const a = item.after;
        assert(a.high > 0 && a.high < s.high);
        assert.equal(a.metadata - s.metadata, s.meta - a.meta);
        assert.equal(a.releasedLow - s.releasedLow, a.lowFree - s.lowFree);
        assert.equal(a.lowFree - s.lowFree, 1);
        break;
    }
    case 'priority': {
        const pid = await launch('pool-cache', 'POOL CACHE READY');
        await fill(32);
        const s = item.before = await stats();
        const limit = s.free+5;
        await command('mmtest-watermark ' + limit + ' ' + limit);
        await recover(a => a.free > limit);
        assert(item.after.releasedHigh > s.releasedHigh);
        const requester = await launch('retry', 'RECLAIM TOUCH PASS');
        assert.match(guestLog().slice(mark), /MEM request pid=[\s\S]*RECLAIM TOUCH PASS/);
        assert((await stats()).releasedHigh > item.after.releasedHigh);
        assert((await api.processes()).some(p => p.pid === pid));
        assert.doesNotMatch(guestLog().slice(mark), /MEM (purge|reclaim) pid=/);
        await api.stop(requester);
        await api.stop(pid);
        break;
    }
    case 'budget': {
        const session = new RunSession(api.channel);
        await session.hello();
        // Keep the window smaller than the two executables' combined pages.
        await command('mmtest-cache-window 12');
        const hot = async () => {
            const r = await session.run('/boot/elf-independent.xqtb',['args']);
            assert.deepEqual([r.reason,r.code],[1,0]);
            await gone(r.pid);
        };
        await hot(); await hot();
        const warm = await stats();
        assert(warm.hot > 0 && warm.cold === 0);
        const pid = await launch('pool-cache', 'POOL CACHE READY');
        await api.stop(pid);
        const scan = item.scan = await stats();
        assert.equal(scan.high, 12);
        assert(scan.cold > 0 && scan.hot >= warm.hot);
        const reads = async () => Number((await command('mmtest-cache-stats')).split(' ')[3]);
        const before = await reads();
        await hot();
        assert.equal(await reads(), before, 'hot executable survived scan');
        await trim(command);
        await command('mmtest-cache-window 0');
        await fill(384);
        const s = item.before = await stats();
        assert.equal(s.high,384);
        await command('mmtest-watermark 0 ' + (s.free + 383));
        await recover(a => a.free >= s.free + 384);
        assert(item.after.turns - s.turns > 300);
        assert(item.after.maxUnits > 0 && item.after.maxUnits <= 256);
        assert.doesNotMatch(guestLog().slice(mark), /MEM (purge|reclaim) pid=/);
        break;
    }
    case 'admission': {
        await gone(await launch('cache-admit', 'CACHE ADMITTED PASS'));
        const s = await stats();
        assert(s.admissions >= start.admissions + 2);
        await gone(await launch('cache-denied', 'CACHE DENIED PASS'));
        assert.equal((await stats()).admissions, s.admissions);
        assert.doesNotMatch(guestLog().slice(mark), /MEM (purge|reclaim) pid=/);
        break;
    }
    }
    await trim(command);
    await until(async () => {
        const end = await stats();
        return end.free === start.free && end.lowFree === start.lowFree && end.slots === start.slots &&
            end.meta === 0 && end.high === 0 && end.low === 0;
    }, 'physical frames, descriptors and temporary mappings returned');
}

async function main() {
    const args = process.argv.slice(2);
    assert.equal(args.length,1);
    if (args[0] === '--list') {
        for (const item of cases) { console.log(item.id); }
        console.log(cases.length + ' cases');
        return;
    }
    for (const [memoryMiB, selected] of [[1024,cases.slice(0,1)],[1012,cases.slice(1,2)],[4096,cases.slice(2)]]) {
        await execute({name:'cache-pressure-'+memoryMiB, memoryMiB, cases:selected,
            async run(api) {
                for (const c of selected) {
                    await api.check(c.name, async item => {
                        try { await runCase(api, item); }
                        finally { await api.command('mmtest-watermark reset'); }
                    });
                }
            }}, path.resolve(args[0]));
    }
}
main().catch(e => { console.error(e.stack); process.exitCode=1; });
