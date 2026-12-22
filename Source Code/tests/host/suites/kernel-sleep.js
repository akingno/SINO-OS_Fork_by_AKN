const assert = require('node:assert/strict');
const cases = require('../../support/kernel-sleep-cases.json');
async function run(api) {
  const {check, command, resources, guestLog, gone, stop, until, memory, symbols, processes, native} = api;
  async function stats() { const b = await memory(symbols.task_sleep_stats, 64); return Array.from({length:16}, (_,i)=>b.readUInt32LE(i*4)); }
  async function start(program, mode) {
    const out = await command('run ' + (program === 'reclaim' ? '-s ' : '') + '/boot/' + program + '.snx ' + mode);
    const pid = Number(out.match(/^Started user process (\d+)\n$/)?.[1]); assert(pid, out); return pid;
  }
  async function stopAll(childFirst = false) { for (;;) { const list = await processes(); if (!list.length) return; await stop(list[childFirst ? list.length-1 : 0].pid); } }
  async function settled(base) { await until(async()=>JSON.stringify(await resources())===JSON.stringify(base), 'all sleep resources returned'); }
  for (const item of cases) await check(item.name, async()=>{
    const base = await resources();
    if (item.name === 'unwind') {
      for (const [mode,site] of [['pipe',1],['completion',2],['terminal',3],['join',4]]) {
        const before = await stats(); await start('probe', '/sleep-' + mode);
        await until(async()=>(await stats())[site] > before[site], mode + ' on retained stack');
        await stopAll(mode === 'terminal'); await settled(base);
        assert((await stats())[site+8] > before[site+8], mode + ' returned through termination');
      }
      let before = await stats(); const pid = await start('reclaim', 'wait-cancel'); await gone(pid); await settled(base);
      assert((await stats())[13] > before[13], 'memory wait unwound');
      before = await stats(); const offset = guestLog().length;
      const spin = await start('spin', ''); const range = await start('reclaim', 'range-cancel');
      await until(()=>guestLog().slice(offset).includes('RANGE READY'), 'range prepared');
      await until(async()=>(await stats())[6] > before[6], 'range sleeping');
      assert(!guestLog().slice(offset).includes('MEM range done pid='), 'range remains pending at cancellation');
      await command('kill ' + range); await gone(range);
      await command('kill ' + spin); await gone(spin);
      await settled(base); assert((await stats())[14] > before[14], 'range initiator unwound');
    } else if (item.name === 'group') {
      const before = await stats(); await start('probe', '/sleep-group');
      await until(async()=>(await stats())[1] >= before[1]+2, 'both group members asleep');
      const free = Number((await command('mem')).match(/\/ (\d+) pages/)?.[1]); assert(free);
      try {
        assert.equal(await command('mmtest-watermark ' + (free+1) + ' ' + (free+1)), '2\n');
        await until(async()=>(await processes()).length===0, 'whole group cleaned');
      } finally { await command('mmtest-watermark reset'); }
      await settled(base); assert((await stats())[9] >= before[9]+2, 'both group members unwound');
    } else {
      const offset = guestLog().length;
      await native('probe', '/schedule', 'SCHEDULER PROBE PASS:');
      assert.match(guestLog().slice(offset), /TASK long syscall IRQ progress PASS/);
      await settled(base);
    }
  });
}
module.exports = {run};
