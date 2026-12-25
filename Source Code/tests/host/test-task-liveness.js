// Explicit independent specialty; shared VM/transport only, never invokes another business suite.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const {execFileSync} = require('node:child_process');
const {sources} = require('../../tools/dev-run');
const {tool} = require('../../tools/host-tools');
const {runVM} = require('../support/regression-vm');
const cases = ['cancel-gated-save','unrelated-save','gate-fairness','bulk-disk-fairness','slow-device-reclaim'].map(name=>({name,id:'task.liveness.'+name}));
const hash = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');

async function runCases(api) {
 const {check,command,launch,stop,gone,until,guestLog,native}=api;
 async function heldSave() {
  const offset=guestLog().length;
  await command('mmtest-hold 1 2');
  if(!api.build.ext2Candidate)await command('disktest 0 2');
  const pid=await launch('probe','/audit-gate');
  if(api.build.ext2Candidate){await until(()=>guestLog().slice(offset).includes('AUDIT SAVE READY'),'fixture written before arming disk delay');await command('disktest 0 50');}
  const marker='MEM test transaction held pid=0x'+pid.toString(16).toUpperCase().padStart(8,'0');
  await until(()=>guestLog().slice(offset).includes(marker),'exact saving process held at range gate');
  assert(guestLog().slice(offset).includes('ATA test delayed wait'),'save entered delayed device I/O');
  assert(!guestLog().slice(offset).includes('AUDIT GATE DONE'),'gate remains closed');
  return {pid,offset};
 }
 for(const item of cases) await check(item.name,async()=>{
  if(item.name==='cancel-gated-save') {
   for(let i=0;i<12;i++) {
    try {
     const {pid,offset}=await heldSave();
     assert(!guestLog().slice(offset).includes('AUDIT SAVE DONE'),'save has not returned through closed gate');
     await stop(pid); await command('sync');
    } finally { await command('mmtest-hold 0 0'); }
   }
  } else if(item.name==='unrelated-save') {
   let held;
   try {
    held=await heldSave();
    const offset=guestLog().length;
    const other=await launch('probe','/disk-speed');
    await until(()=>guestLog().slice(offset).includes('DISK SPEED DONE'),'unrelated save completes with gate held',5000);
    await gone(other);
    assert(!guestLog().slice(held.offset).includes('AUDIT GATE DONE'),'original gate still held after other save');
    assert((await api.processes()).some(p=>p.pid===held.pid),'held process remains live');
   } finally { await command('mmtest-hold 0 0'); }
   await gone(held.pid);
  } else if(item.name==='gate-fairness') {
   await native('probe','/audit-fair','AUDIT FAIR DONE');
  } else if(item.name==='bulk-disk-fairness') {
   await native('probe','/audit-bulk','AUDIT BULK DONE');
  } else {
   const offset=guestLog().length;
   await command('disktest 0 500'); const writer=await launch('probe','/disk-a');
   await until(()=>guestLog().slice(offset).includes('ATA test delayed wait'),'slow hardware');
   await command('kill '+writer);
   const victim=await launch('spin');
   const free=await api.value('free_pages'); const begin=Date.now();
   try {
    await command(`mmtest-watermark ${free+1} ${free+1}`);
    await gone(victim);
    const elapsed=Date.now()-begin; assert(elapsed>=500 && elapsed<2500,'bounded slow-device grace: '+elapsed);
    if(api.build.ext2Candidate){assert((await api.processes()).some(p=>p.pid===writer),'second victim released while the slow writer still awaits device unwind');}
    else assert(!guestLog().slice(offset).includes('STORAGE committed generation'),'second victim released before slow I/O');
   } finally {await command('mmtest-watermark reset');}
   await gone(writer); await command('sync');
  }
  assert.equal((await api.processes()).length,0);
 });
}
async function main(args) {
    if (args.length === 1 && args[0] === '--list') {
        console.log(cases.map(item => item.id + '  ' + item.name).join('\n') + '\n' + cases.length + ' cases');
        return;
    }
    assert.equal(args.length, 1, 'Usage: node tests/host/test-task-liveness.js <ShellBridge build directory>|--list');
    const directory = path.resolve(args[0]);
    const build = JSON.parse(fs.readFileSync(path.join(directory, 'build.json'), 'utf8').replace(/^\uFEFF/, ''));
    assert.equal(sources().sha256, build.sourceSha256, 'source identity before task-liveness tests');
    assert.equal(hash(build.iso), build.isoSha256, 'ISO identity');
    const symbols = path.join(directory, 'kernel-normal.exe');
    const name = 'task-liveness-' + crypto.randomBytes(4).toString('hex');
    const binary = path.join(directory, name + '-kernel.bin');
    execFileSync(tool('objcopy'), ['-O', 'binary', symbols, binary], {windowsHide:true});
    assert.equal(hash(binary), build.kernelSha256, 'matching symbol snapshot');
    build.symbolsSha256 = hash(symbols);
    const result = await runVM({directory, build, name,
        definition:{run:runCases, cases, checks:cases.length}, seeds:new Map()});
    assert.equal(sources().sha256, build.sourceSha256, 'source identity after task-liveness tests');
    assert.equal(hash(build.iso), build.isoSha256, 'ISO unchanged');
    const report = path.join(directory, 'task-liveness-report.json');
    fs.writeFileSync(report, JSON.stringify({result:'PASS', checks:result.checks, buildId:build.buildId,
        cases:cases.map(item => ({...item, result:'PASS'})), vmReport:result.report}, null, 2));
    console.log('PASS task-liveness: ' + cases.length + ' cases\nReport: ' + report);
}
main(process.argv.slice(2)).catch(error => { console.error(error.stack); process.exitCode = 1; });
