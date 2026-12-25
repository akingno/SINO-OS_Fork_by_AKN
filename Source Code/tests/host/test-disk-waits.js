const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const {execFileSync, spawn} = require('node:child_process');
const net = require('node:net');
const root = path.resolve(__dirname, '../..');
const {sources, qemuPath} = require(path.join(root, 'tools/dev-run'));
const {tool} = require(path.join(root, 'tools/host-tools'));
const {runVM} = require(path.join(root, 'tests/support/regression-vm'));
const {volume} = require(path.join(root, 'tools/test-volume'));
const {RunSession} = require(path.join(root, 'tools/run-channel'));
const {QMP} = require(path.join(root, 'tools/qmp'));
const vm = require(path.join(root, 'tools/vm-config'));
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
const hash = file => crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
const cases = [
  {id:'storage.wait.concurrent-snapshot', name:'concurrent-snapshot'},
  {id:'storage.wait.progress-and-cancellation', name:'progress-and-cancellation'},
  {id:'storage.wait.diskless-console', name:'diskless-console'},
  {id:'storage.wait.command-buffer-ownership', name:'command-buffer-ownership'}
];
async function diskless(directory, normal) {
  const build = JSON.parse(fs.readFileSync(path.join(normal, 'build.json'), 'utf8'));
  assert.equal(build.sourceSha256, sources().sha256); assert.equal(hash(build.iso), build.isoSha256);
  const folder = fs.mkdtempSync(path.join(directory, 'diskless-'));
  fs.copyFileSync(build.iso, path.join(folder, 'SINO.iso'));
  const server = net.createServer(); await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
  const port = server.address().port; await new Promise(resolve => server.close(resolve));
  const exe = qemuPath(); let firmware = path.join(path.dirname(exe), 'share');
  if (fs.existsSync(path.join(firmware, 'qemu/bios-256k.bin'))) firmware = path.join(firmware, 'qemu');
  const stderr = fs.openSync(path.join(folder, 'stderr.log'), 'wx');
  const child = spawn(exe, ['-L',firmware,'-machine','pc,vmport=on','-accel','tcg',...vm.args(),
    '-display','none','-monitor','none','-serial','none','-nic','none','-no-reboot',
    '-drive','file=SINO.iso,format=raw,media=cdrom,if=ide,index=2,readonly=on','-boot','order=d',
    '-debugcon','file:kernel.log','-global','isa-debugcon.iobase=0xe9',
    '-qmp',`tcp:127.0.0.1:${port},server=on,wait=off`], {cwd:folder,windowsHide:true,stdio:['ignore','ignore',stderr]});
  fs.closeSync(stderr); let error; child.on('error', e => error=e);
  const stopped = new Promise(resolve => child.once('close',resolve)); let q;
  const log = () => fs.existsSync(path.join(folder,'kernel.log')) ? fs.readFileSync(path.join(folder,'kernel.log'),'utf8') : '';
  async function until(fn) { const end=Date.now()+25000; while(!await fn()) {
    if(error)throw error; assert(child.exitCode===null && !/KERNEL PANIC|USER PROBE FAIL/.test(log()));
    assert(Date.now()<end,'diskless boot/console timeout'); await sleep(40);
  }}
  try {
    await until(()=>log().includes('CONSOLE SHELL ready\n'));
    assert(log().includes(build.ext2Candidate?'EXT2 system root ready; data status=0xFFFFFFFC':'STORAGE no writable ATA data volume; RAM mode'));
    assert(log().includes('SINO CLI ready\n'));
    q = await new QMP(port).connect(); await vm.verify(q);
    assert.equal((await q.call('query-block')).filter(b=>b.inserted).length,1,'only CD-ROM attached');
    for (const key of build.ext2Candidate?['t','o','u','c','h','spc','x','ret']:['s','y','n','c','ret']) {
      await q.call('send-key',{keys:[{type:'qcode',data:key}],'hold-time':15}); await sleep(65);
    }
    let screen;
    await until(async()=>{
      const target=path.join(folder,'vga.bin'); await q.hmp(`pmemsave 0xb8000 4000 "${target.replaceAll('\\','/')}"`);
      const bytes=fs.readFileSync(target); screen=Array.from({length:2000},(_,i)=>String.fromCharCode(bytes[i*2])).join('');
      return /error|failed|read-only session/i.test(screen);
    });
    return {folder,screen,buildId:build.buildId};
  } finally { if(q)q.close(); if(child.exitCode===null)child.kill(); await stopped; }
}
async function main(args) {
  const choice = args.find(a=>a.startsWith('--case='))?.slice(7);
  args = args.filter(a=>!a.startsWith('--case='));
  if(args[0]==='--list') { console.log(cases.filter(c=>!choice||c.name===choice).map(c=>c.id+'  '+c.name).join('\n')); return; }
  assert.equal(args.length,2,'test-disk-waits.js <ShellBridge directory> <ordinary directory>');
  const directory=path.resolve(args[0]), normal=path.resolve(args[1]);
  const build=JSON.parse(fs.readFileSync(path.join(directory,'build.json'),'utf8'));
  assert.equal(sources().sha256,build.sourceSha256); assert.equal(hash(build.iso),build.isoSha256);
  const symbols=path.join(directory,'kernel-normal.exe');
  const binary=path.join(directory,'disk-waits-kernel.bin');
  execFileSync(tool('objcopy'),['-O','binary',symbols,binary],{windowsHide:true});
  assert.equal(hash(binary),build.kernelSha256); build.symbolsSha256=hash(symbols);
  const report={result:'FAIL',buildId:build.buildId,cases:[],phases:[]};
  const reportFile=path.join(directory,'disk-waits-report.json'); const seeds=new Map();
  async function phase(label, item, run, extra={}) {
    const name='disk-'+label+'-'+crypto.randomBytes(3).toString('hex');
    const result=await runVM({directory,build,name,seeds,definition:{cases:[item],checks:1,run:async api=>{
      await api.check(item.name,()=>run(api));
    },...extra}}); report.phases.push(result); return name;
  }
  try {
    let syncMilliseconds;
    if (!choice || choice===cases[0].name) {
    const first=await phase('write',cases[0],async api=>{
      const {command,launch,until,gone,guestLog}=api;
      const durations=[];
      for (const competitors of [0,1,3]) {
        const spins=[];
        for(let i=0;i<competitors;i++) spins.push(await launch('spin'));
        const faults=await api.value('process_faults'), exits=await api.value('process_exits');
        const offset=guestLog().length, start=Date.now();
        const pid=await launch('probe','/disk-speed');
        await until(()=>guestLog().slice(offset).includes('DISK SPEED DONE'),'save completed');
        // Measure the operation, not bounded image/stack cleanup behind CPU peers.
        durations.push(Date.now()-start);
        await gone(pid);
        assert.equal(await api.value('process_faults'),faults);
        assert.equal(await api.value('process_exits'),exits+1);
        for(const pid of spins) await api.stop(pid);
      }
      assert(durations[1] <= Math.max(250,durations[0]*5) && durations[2] <= Math.max(250,durations[0]*5), 'disk completion latency with CPU competitors: '+durations);
      report.cpuTimings=durations;
      await command('disktest 0 25');
      const a=await launch('probe','/disk-a'), b=await launch('probe','/disk-b');
      await until(()=>guestLog().includes('DISK A DONE')&&guestLog().includes('DISK B DONE'),'both commits completed');
      await gone(a); await gone(b);
      await command('echo timing > timing.txt');
      const start=Date.now(); await command('sync'); syncMilliseconds=Date.now()-start;
    },{snapshot:records=>{
      for(const [name,bias] of [['a',11],['b',23]]) {
        const bytes=records.get('/home/user/disk-'+name)?.data; assert.equal(bytes?.length,8192);
        for(let i=0;i<bytes.length;i++)assert.equal(bytes[i],(i*7+2+bias)&255);
      }
    }});
    await phase('cold',cases[0],api=>api.native('probe','/disk-verify','DISK COLD VERIFIED'),{seedFrom:first});
    report.cases.push({...cases[0],result:'PASS',syncMilliseconds});
    }
    if (!choice || choice===cases[1].name) {
    await phase('wait',cases[1],async api=>{
      const {command,launch,until,gone,stop,guestLog,memory,symbols,resources}=api;
      const stats=async()=>await memory(symbols.task_schedule_stats,60);
      const before=await stats(); const spin=await launch('spin');
      await command('disktest 0 140'); const offset=guestLog().length;
      const a=await launch('probe','/disk-a');
      await until(()=>guestLog().slice(offset).includes('ATA test delayed wait'),'actual device wait');
      // Reads and enumeration must complete before the deliberately slow save.
      await api.native('probe','/disk-read','DISK READ DONE');
      assert(!guestLog().slice(offset).includes('STORAGE committed generation'), 'read did not wait for the snapshot');
      const b=await launch('probe','/disk-b'); await sleep(50);
      assert(!guestLog().slice(offset).includes('DISK B DONE'), 'mutator waited for snapshot ownership');
      assert((await stats()).readUInt32LE(4)>before.readUInt32LE(4)+2,'other threads dispatched while disk request sleeps');
      await command('kill '+a); await command('kill '+b); await stop(spin);
      const idle=await stats(); await sleep(80);
      assert((await stats()).readUInt32LE(28)>idle.readUInt32LE(28),'termination waiting on device allows HLT');
      await gone(a); await gone(b);
      const ended=guestLog().slice(offset);
      if(build.ext2Candidate){assert(ended.includes('ATA test delayed wait'),'terminated writer waited on the actual device');assert(!ended.includes('DISK A DONE'),'canceled writer did not report success');}else assert(ended.includes('STORAGE committed generation'), 'terminated writer completed its in-flight save');
      assert(!/STORAGE failed|SYS_SYNC failed|ATA channel stopped/.test(ended), 'cancellation is not an I/O failure');
      await command('sync');
      const offset2=guestLog().length;
      if(build.ext2Candidate){
        const pid=await launch('probe','/disk-output');
        await until(()=>guestLog().slice(offset2).includes('DISK COMMIT READY'),'prepared commit output');
        await command('disktest 0 30');
        await until(()=>guestLog().slice(offset2).includes('DISK OUTPUT REVALIDATED'),'output revalidated');await gone(pid);
      }else{await command('disktest 0 30');await api.native('probe','/disk-output','DISK OUTPUT REVALIDATED');}
      assert(guestLog().slice(offset2).includes('DISK OUTPUT REMOVED'));
      await command('disktest 1 0',1); // lost data-input IRQ; reset quiesces channel
      await command('echo reset-ok > reset.txt'); await command('sync');
      await command('disktest 2 0',1); // failed reset disables incomplete channel
      assert(guestLog().includes('ATA channel stopped after incomplete command'));
      await command('echo stopped > stopped.txt',build.ext2Candidate?1:0); await command('sync',1);
      assert.equal((await api.processes()).length,0);
    });
    report.cases.push({...cases[1],result:'PASS'});
    }
    if (!choice || choice===cases[3].name) {
    await phase('protocol',cases[3],async api=>{
      const {channel,command,until,guestLog}=api;

      await command('echo pending > pending.txt');if(build.ext2Candidate)await command('cp /boot/probe.snx /home/user/protocol-probe.snx');await command('disktest 0 40');const session=new RunSession(channel);await session.hello();
      const original=channel.receive, frames=[]; let bytes=Buffer.alloc(0);
      channel.receive=function(chunk){ bytes=Buffer.concat([bytes,chunk]); while(bytes.length>=20){
        const n=bytes.readUInt32LE(16); assert(n<=8192); if(bytes.length<20+n)return;
        frames.push({magic:bytes.toString('ascii',0,4),id:bytes.readUInt32LE(4),status:bytes.readInt32LE(8),body:Buffer.from(bytes.subarray(20,20+n))});
        bytes=bytes.subarray(20+n);
      }};
      function send(magic,id,body){const b=Buffer.from(body);const f=Buffer.alloc(12+b.length);f.write(magic);f.writeUInt32LE(id,4);f.writeUInt32LE(b.length,8);b.copy(f,12);channel.socket.write(f);}
      try {
        const offset=guestLog().length;
        send('SCS1',70001,build.ext2Candidate?'run /home/user/protocol-probe.snx /disk-read':'sync');
        await until(()=>guestLog().slice(offset).includes('ATA test delayed wait'),'command owns its private buffer');
        send('SCS1',70002,'echo must-not-run');
        const heartbeat=Buffer.alloc(12);heartbeat.writeUInt32LE(6);session.nonce.copy(heartbeat,4);
        send('SCS2',++session.id,heartbeat);
        await until(()=>frames.length===3,'busy rejection, heartbeat, original command result');
        assert.equal(frames.find(f=>f.id===70002).status,-6);
        const pong=frames.find(f=>f.magic==='SCR2');assert.equal(pong.status,0);assert(pong.body.equals(session.nonce));
        const saved=frames.find(f=>f.id===70001);assert.equal(saved.status,0);if(build.ext2Candidate)assert.match(saved.body.toString(),/^Started user process \d+\n$/);else assert.equal(saved.body.toString(),'Home data saved.\n');
        assert(frames.indexOf(pong)<frames.indexOf(saved),'lease control handled while sync sleeps');
        assert.equal(bytes.length,0);
      } finally {channel.receive=original;}
      assert.equal(await command('echo independent'),'independent\n');
    });
    report.cases.push({...cases[3],result:'PASS'});
    }
    if (!choice || choice===cases[2].name) report.cases.push({...cases[2],result:'PASS',...await diskless(directory,normal)});
    assert.equal(report.cases.length,choice?1:cases.length);
    assert.equal(sources().sha256,build.sourceSha256);report.result='PASS';
  } finally { fs.writeFileSync(reportFile,JSON.stringify(report,null,2)); }
  console.log('PASS disk-waits: '+report.cases.length+' cases\nReport: '+reportFile);
}
main(process.argv.slice(2)).catch(e=>{console.error(e.stack);process.exitCode=1;});
