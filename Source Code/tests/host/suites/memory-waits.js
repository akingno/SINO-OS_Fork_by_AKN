const assert = require('node:assert/strict');
const cases = require('../../support/memory-wait-cases.json');
async function run(api) {
    const {check, command, resources, guestLog, gone, value} = api;
    for (const item of cases) {
        await check(item.name, async () => {
            for (const mode of item.modes ?? [item.name]) {
              const baseline = await resources();
              const faults = await value('process_faults');
              const offset = guestLog().length;
              const strict = !['completion', 'terminal-parent'].includes(mode) && !item.modes;
              const output = await command('run ' + (strict ? '-s ' : '') + '/boot/reclaim.xqtb wait-' + mode);
              const pid = Number(output.match(/^Started user process (\d+)\n$/)?.[1]);
              assert(pid, output);
              await gone(pid);
              const log = guestLog().slice(offset);
              assert(log.includes('MM PROBE injected stage=' + (mode === 'table' ? '0x00000002' : '0x00000003')), log);
              assert.match(log, /MEM request pid=/);
              if (mode === 'terminal-parent') { assert.match(log, /reason=retry-limit/); }
              assert(log.includes(mode === 'cancel' ? 'MEMORY WAIT CANCEL ACTIVE' :
                  'MEMORY WAIT PASS wait-' + mode), log);
              assert.equal(await value('process_faults'), faults, 'contained object waits do not fault');
              assert.deepEqual(await resources(), baseline, 'pages, objects, observer links and reservations reclaimed');
            }
        });
    }
}
module.exports = {run};
