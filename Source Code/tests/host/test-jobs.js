const assert = require('node:assert/strict');
const {runSpecialty} = require('../support/specialty');
const cases = ['cancel','raw','linger','multiwait','storage'].map(name=>({name,id:'job.'+name}));
async function runCases(api) {
  for (const item of cases) await api.check(item.name, async()=> {
    if(item.name==='storage') { await api.command('echo job > job-fixture'); await api.command('sync'); }
    const baseline = await api.resources();
    const offset = api.guestLog().length;
    const faults = await api.value('process_faults');
    const pid = await api.launch('probe','/j17-'+item.name);
    if(item.name==='storage'&&api.build.ext2System){await api.until(()=>api.guestLog().slice(offset).includes('JOB STORAGE READY'),'storage grants ready');await api.command('disktest 0 80');await api.command('probe-continue');}
    await api.until(() => api.guestLog().slice(offset).includes('JOB PASS '+item.name), item.name);
    await api.gone(pid);
    await api.until(async () => (await api.processes()).length === 0, 'all descendants reaped');
    assert.equal(await api.value('process_faults'), faults, 'no unexpected process fault');
    assert.deepEqual(await api.resources(),baseline,'all resources reclaimed');
    if(item.name==='storage') {
      assert(api.guestLog().slice(offset).includes('ATA test delayed wait'),'real device delay exercised');
      await api.command('disktest 0 0'); await api.command('rm job-fixture');
    }
  });
}
runSpecialty({name:'jobs', cases, run:runCases});
