// Explicit independent specialty; shared VM/transport only, never invokes another business suite.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const {execFileSync} = require('node:child_process');
const {sources} = require('../../tools/dev-run');
const {tool} = require('../../tools/host-tools');
const {runVM} = require('../support/regression-vm');
const cases = ['cancel','raw','linger','multiwait','storage'].map(name=>({name,id:'job.'+name}));
const hash = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');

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
async function main(args) {
    if (args.length === 1 && args[0] === '--list') {
        console.log(cases.map(item => item.id + '  ' + item.name).join('\n') + '\n' + cases.length + ' cases');
        return;
    }
    assert.equal(args.length, 1, 'Usage: node tests/host/test-jobs.js <ShellBridge build directory>|--list');
    const directory = path.resolve(args[0]);
    const build = JSON.parse(fs.readFileSync(path.join(directory, 'build.json'), 'utf8').replace(/^\uFEFF/, ''));
    assert.equal(sources().sha256, build.sourceSha256, 'source identity before process tests');
    assert.equal(hash(build.bootDisk), build.bootImageSha256, 'boot image identity');
    const symbols = path.join(directory, 'kernel-normal.exe');
    const name = 'jobs-'  + crypto.randomBytes(4).toString('hex');
    const binary = path.join(directory, name + '-kernel.bin');
    execFileSync(tool('objcopy'), ['-O', 'binary', symbols, binary], {windowsHide:true});
    assert.equal(hash(binary), build.kernelSha256, 'matching symbol snapshot');
    build.symbolsSha256 = hash(symbols);
    const result = await runVM({directory, build, name,
        definition:{run:runCases, cases, checks:cases.length}, seeds:new Map()});
    assert.equal(sources().sha256, build.sourceSha256, 'source identity after process tests');
    assert.equal(hash(build.bootDisk), build.bootImageSha256, 'boot image unchanged');
    const report = path.join(directory, 'jobs-report.json');
    fs.writeFileSync(report, JSON.stringify({result:'PASS', checks:result.checks, buildId:build.buildId,
        cases:cases.map(item => ({...item, result:'PASS'})), vmReport:result.report}, null, 2));
    console.log('PASS jobs: ' + cases.length + ' cases\nReport: ' + report);
}
main(process.argv.slice(2)).catch(error => { console.error(error.stack); process.exitCode = 1; });
