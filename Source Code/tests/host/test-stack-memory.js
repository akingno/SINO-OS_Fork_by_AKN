// Explicit independent specialty; shared VM/transport only, never invokes another business suite.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const {execFileSync} = require('node:child_process');
const {sources} = require('../../tools/dev-run');
const {tool} = require('../../tools/host-tools');
const {runVM} = require('../support/regression-vm');
const cases = ['lazy-maximum-stack','background-admission','lazy-first-touch-oom','resident-reclaim-score'].map(name=>({name,id:'memory.stack.'+name}));
const hash = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');

async function runCases(api) {
 const {check,command,resources,guestLog,until,gone,value,processes}=api;
 async function start(mode) {
  const out=await command('run -s /boot/probe.xqtb '+mode);
  const pid=Number(out.match(/^Started user process (\d+)\n$/)?.[1]); assert(pid,out); return pid;
 }
 for(const item of cases) await check(item.name,async()=>{
  const base=await resources(), offset=guestLog().length, faults=await value('process_faults');
  const log=()=>guestLog().slice(offset);
  if(item.name==='lazy-maximum-stack') {
   const pid=await start('/stack-lazy'); await until(()=>log().includes('STACK LAZY READY'),'63 sparse 1 MiB stacks');
   const list=await processes(); assert.equal(list.find(p=>p.pid===pid)?.pages,63);
   assert(base.freePages-(await resources()).freePages<512,'reservations do not eagerly allocate 63 MiB');
   try { await command(`mmtest-watermark 0 ${base.freePages+1}`); await until(()=>log().includes('STACK LAZY ACK'),'pressure handshake acknowledged'); }
   finally {await command('mmtest-watermark reset');}
   await until(()=>log().includes('STACK LAZY PASS'),'full upper-bound stack and joined cleanup'); await gone(pid);
  } else if(item.name==='background-admission') {
   const pid=await start('/stack-admission'); await until(()=>log().includes('STACK ADMISSION READY'),'background creation barrier');
   const before=await resources();
   try { await command(`mmtest-watermark 0 ${base.freePages+1}`); await until(()=>log().includes('STACK ADMISSION DENIED'),'creation denied at Low'); assert.deepEqual(await resources(),before); }
   finally {await command('mmtest-watermark reset');}
   await until(()=>log().includes('STACK ADMISSION PASS'),'creation after recovery'); await gone(pid);
  } else if(item.name==='lazy-first-touch-oom') {
   let pid=await start('/stack-oom'); await until(()=>log().includes('STACK OOM PASS'),'stack fault recovered'); await gone(pid);
   assert.match(log(),/injected stage=0x0000000B/i); assert.match(log(),/MEM request pid=/);
   assert.equal(await value('process_faults'),faults);
   pid=await start('/stack-oom-hard'); await gone(pid);
   await until(async()=>await value('process_faults')===faults+1,'stack OOM contained');
  } else {
   const heavy=await start('/stack-reclaim'); await until(()=>log().includes('STACK RESIDENT READY'),'resident stack owner');
   const light=await start('/stack-anon'); await until(()=>log().includes('STACK ANON READY'),'smaller anonymous owner');
   const list=await processes(); assert(list.find(p=>p.pid===heavy).pages>list.find(p=>p.pid===light).pages);
   const free=await value('free_pages');
   try {await command(`mmtest-watermark ${free+1} ${free+1}`); await gone(heavy); assert((await processes()).some(p=>p.pid===light),'larger stack owner selected first');}
   finally {await command('mmtest-watermark reset');}
   await api.stop(light);
  }
  await until(async()=>JSON.stringify(await resources())===JSON.stringify(base),'all stack and metadata resources returned');
  assert.equal((await processes()).length,0);
  assert.equal(await value('process_faults'),faults+(item.name==='lazy-first-touch-oom'?1:0));
 });
}
async function main(args) {
    if (args.length === 1 && args[0] === '--list') {
        console.log(cases.map(item => item.id + '  ' + item.name).join('\n') + '\n' + cases.length + ' cases');
        return;
    }
    assert.equal(args.length, 1, 'Usage: node tests/host/test-stack-memory.js <ShellBridge build directory>|--list');
    const directory = path.resolve(args[0]);
    const build = JSON.parse(fs.readFileSync(path.join(directory, 'build.json'), 'utf8').replace(/^\uFEFF/, ''));
    assert.equal(sources().sha256, build.sourceSha256, 'source identity before stack-memory tests');
    assert.equal(hash(build.bootDisk), build.bootImageSha256, 'boot image identity');
    const symbols = path.join(directory, 'kernel-normal.exe');
    const name = 'stack-memory-' + crypto.randomBytes(4).toString('hex');
    const binary = path.join(directory, name + '-kernel.bin');
    execFileSync(tool('objcopy'), ['-O', 'binary', symbols, binary], {windowsHide:true});
    assert.equal(hash(binary), build.kernelSha256, 'matching symbol snapshot');
    build.symbolsSha256 = hash(symbols);
    const result = await runVM({directory, build, name,
        definition:{run:runCases, cases, checks:cases.length}, seeds:new Map()});
    assert.equal(sources().sha256, build.sourceSha256, 'source identity after stack-memory tests');
    assert.equal(hash(build.bootDisk), build.bootImageSha256, 'boot image unchanged');
    const report = path.join(directory, 'stack-memory-report.json');
    fs.writeFileSync(report, JSON.stringify({result:'PASS', checks:result.checks, buildId:build.buildId,
        cases:cases.map(item => ({...item, result:'PASS'})), vmReport:result.report}, null, 2));
    console.log('PASS stack-memory: ' + cases.length + ' cases\nReport: ' + report);
}
main(process.argv.slice(2)).catch(error => { console.error(error.stack); process.exitCode = 1; });
