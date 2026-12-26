const assert=require('node:assert/strict');
const cases=['keys','once','orphan','many','children'].map(name=>({name,id:'job.events.'+name}));
require('../support/specialty').runSpecialty({
  name:'job-events',cases,
  async run(api) {
    for (const {name} of cases) await api.check(name,async()=>{
      const before=await api.resources(),offset=api.guestLog().length;
      const pid=await api.launch('probe','/j17-z'+name);
      await api.until(()=>api.guestLog().slice(offset).includes('JOB EVENT PASS '+name),'job '+name);
      await api.gone(pid);
      await api.until(async()=>!(await api.processes()).length,'session reaped');
      assert.deepEqual(await api.resources(),before);
    });
  }
});
