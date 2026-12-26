// Explicit independent specialty; shared VM/transport only, never invokes another business suite.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const {execFileSync} = require('node:child_process');
const {sources} = require('../../tools/dev-run');
const {tool} = require('../../tools/host-tools');
const {runVM} = require('../support/regression-vm');
const latencyOnly=process.argv.includes('--latency');
const cases = [...(latencyOnly?[]:[{name:'fields',id:'scheduler.fields'}]),{name:'latency',id:'scheduler.latency'}];
const hash = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');

async function runCases(api) {
 for(const item of cases) await api.check(item.name,async()=> {
  if(item.name==='latency') {
   const before=await api.resources(), offset=api.guestLog().length;
   const faults=await api.value('process_faults'), exits=await api.value('process_exits');
   const pid=await api.launch('probe','/schedule-latency');
   await api.until(()=>api.guestLog().slice(offset).includes('SCHED LATENCY PASS'),'sampled wake latency',120000);
   await api.gone(pid);
   const log=api.guestLog().slice(offset);
   for(const workers of [1,8,63]) assert.match(log,new RegExp('SCHED LATENCY workers='+workers+' ticks=\\d+'));
   assert.match(log,/SCHED EVENT samples=16 total=\d+ max=\d+/);
   assert.match(log,/SCHED TIMER samples=16 total=\d+ max=\d+/);
   assert.equal(await api.value('process_faults'),faults);
   assert.equal(await api.value('process_exits'),exits+1);
   assert.deepEqual(await api.resources(),before,'latency workers release all resources');
   return;
  }
    const before=await api.resources();
    const offset=api.guestLog().length, faults=await api.value('process_faults');
    const pid=await api.launch('probe','/p16-scheduling');
    await api.until(()=>api.guestLog().slice(offset).includes('SCHED FIELDS PASS'),'scheduler fields');
    await api.gone(pid); assert.equal(await api.value('process_faults'),faults);
    assert.deepEqual(await api.resources(),before,'scheduler field probe releases all resources');
  });
}
async function main(args) {
    args=args.filter(arg=>arg!=='--latency');
    if (args.length === 1 && args[0] === '--list') {
        console.log(cases.map(item => item.id + '  ' + item.name).join('\n') + '\n' + cases.length + ' cases');
        return;
    }
    assert.equal(args.length, 1, 'Usage: node tests/host/test-scheduling.js <ShellBridge build directory>|--list [--latency]');
    const directory = path.resolve(args[0]);
    const build = JSON.parse(fs.readFileSync(path.join(directory, 'build.json'), 'utf8').replace(/^\uFEFF/, ''));
    assert.equal(sources().sha256, build.sourceSha256, 'source identity before scheduling tests');
    assert.equal(hash(build.bootDisk), build.bootImageSha256, 'boot image identity');
    const symbols = path.join(directory, 'kernel-normal.exe');
    const name = 'scheduling-'  + crypto.randomBytes(4).toString('hex');
    const binary = path.join(directory, name + '-kernel.bin');
    execFileSync(tool('objcopy'), ['-O', 'binary', symbols, binary], {windowsHide:true});
    assert.equal(hash(binary), build.kernelSha256, 'matching symbol snapshot');
    build.symbolsSha256 = hash(symbols);
    const result = await runVM({directory, build, name,
        definition:{run:runCases, cases, checks:cases.length}, seeds:new Map()});
    assert.equal(sources().sha256, build.sourceSha256, 'source identity after scheduling tests');
    assert.equal(hash(build.bootDisk), build.bootImageSha256, 'boot image unchanged');
    const report = path.join(directory, latencyOnly?'scheduling-latency-report.json':'scheduling-report.json');
    fs.writeFileSync(report, JSON.stringify({result:'PASS', checks:result.checks, buildId:build.buildId,
        cases:cases.map(item => ({...item, result:'PASS'})), vmReport:result.report}, null, 2));
    console.log('PASS scheduling: ' + cases.length + ' cases\nReport: ' + report);
}
main(process.argv.slice(2)).catch(error => { console.error(error.stack); process.exitCode = 1; });
