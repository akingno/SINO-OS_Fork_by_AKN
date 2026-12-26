const assert=require('node:assert/strict');
const background=process.argv.includes('--background');
if(background) process.argv.splice(process.argv.indexOf('--background'),1);
const cases=(background?['resume']:['keys','orphan','many','children']).map(name=>({name,id:'job.events.'+name}));
require('../support/specialty').runSpecialty({
  name:background?'job-background':'job-events',cases,
  async run(api) {
    for (const {name} of cases) await api.check(name,async()=>{
      const before=await api.resources(),offset=api.guestLog().length;
      const faults=await api.value('process_faults');
      const pid=await api.launch('probe','/j17-z'+name);
      await api.until(()=>api.guestLog().slice(offset).includes('JOB EVENT PASS '+name),'job '+name);
      await api.gone(pid);
      await api.until(async()=>!(await api.processes()).length,'session reaped');
      assert.equal(await api.value('process_faults'),faults,'no unexpected process fault');
      assert.deepEqual(await api.resources(),before);
    });
  }
});
