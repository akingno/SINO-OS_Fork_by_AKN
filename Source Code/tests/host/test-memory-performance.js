// Explicit independent specialty; shared VM/transport only, never invokes another business suite.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const {execFileSync} = require('node:child_process');
const {sources} = require('../../tools/dev-run');
const {tool} = require('../../tools/host-tools');
const {runVM} = require('../support/regression-vm');
const cleanup=process.argv.includes('--cleanup');
const cases=(cleanup ? ['exit','pingpong'] : ['unmap','account']).map(name=>({id:'memory.performance.'+name,name}));
async function run(api) {
 for(const item of cases) await api.check(item.name,async()=>{
  if(item.name==='pingpong') {
   const before=await api.resources(), offset=api.guestLog().length;
   const pid=await api.launch('reclaim','perf-pingpong');
   await api.until(()=>api.guestLog().slice(offset).includes('PERF PINGPONG PASS'),'cleanup throughput',60000);
   await api.gone(pid);
   assert.deepEqual(await api.resources(),before,'ping pong and large child release resources');
   return;
  }
  const spin=await api.launch('spin');
  try {
   if(item.name==='exit') {
    const offset=api.guestLog().length, pid=await api.launch('reclaim','perf-exit');
    await api.until(()=>api.guestLog().slice(offset).includes('PERF EXIT READY'),'resident exit ready');
    const begin=Date.now(); await api.gone(pid); assert(Date.now()-begin<1000,'64 MiB cleanup within one second under CPU load');
   } else {
    const offset=api.guestLog().length, faults=await api.value('process_faults'), exits=await api.value('process_exits');
    const pid=await api.launch('reclaim','perf-'+item.name);
    await api.until(()=>api.guestLog().slice(offset).includes('MEMORY PERF PASS'),'memory performance result');
    await api.gone(pid);
    assert.equal(await api.value('process_faults'),faults,'no memory performance fault');
    assert.equal(await api.value('process_exits'),exits+(item.name==='account'?2:1),'all expected parent/child exits');
   }
  } finally {await api.stop(spin);}
 });
}
const hash = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');

async function main(args) {
    args=args.filter(arg=>arg!=='--cleanup');
    if (args.length === 1 && args[0] === '--list') {
        console.log(cases.map(item => item.id + '  ' + item.name).join('\n') + '\n' + cases.length + ' cases');
        return;
    }
    assert.equal(args.length, 1, 'Usage: node tests/host/test-memory-performance.js <ShellBridge build directory>|--list');
    const directory = path.resolve(args[0]);
    const build = JSON.parse(fs.readFileSync(path.join(directory, 'build.json'), 'utf8').replace(/^\uFEFF/, ''));
    assert.equal(sources().sha256, build.sourceSha256, 'source identity before memory performance tests');
    assert.equal(hash(build.bootDisk), build.bootImageSha256, 'boot image identity');
    const symbols = path.join(directory, 'kernel-normal.exe');
    const name = 'memory-performance-' + crypto.randomBytes(4).toString('hex');
    const binary = path.join(directory, name + '-kernel.bin');
    execFileSync(tool('objcopy'), ['-O', 'binary', symbols, binary], {windowsHide:true});
    assert.equal(hash(binary), build.kernelSha256, 'matching symbol snapshot');
    build.symbolsSha256 = hash(symbols);
    const result = await runVM({directory, build, name,
        definition:{run, cases, checks:cases.length}, seeds:new Map()});
    assert.equal(sources().sha256, build.sourceSha256, 'source identity after memory performance tests');
    assert.equal(hash(build.bootDisk), build.bootImageSha256, 'boot image unchanged');
    const report = path.join(directory, cleanup ? 'memory-performance-cleanup-report.json' : 'memory-performance-report.json');
    fs.writeFileSync(report, JSON.stringify({result:'PASS', checks:result.checks, buildId:build.buildId,
        cases:cases.map(item => ({...item, result:'PASS'})), vmReport:result.report}, null, 2));
    console.log('PASS memory performance: ' + cases.length + ' cases\nReport: ' + report);
}
main(process.argv.slice(2)).catch(error => { console.error(error.stack); process.exitCode = 1; });
