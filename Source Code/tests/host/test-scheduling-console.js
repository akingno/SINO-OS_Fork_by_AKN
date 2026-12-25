/* Real VGA text and PS/2 input; no desktop, scene, screenshot or mouse helpers. */
const fs = require('node:fs'), path = require('node:path'), net = require('node:net');
const assert = require('node:assert/strict');
const {spawn, execFileSync} = require('node:child_process');
const {createHash} = require('node:crypto');
const root = path.resolve(__dirname, '../..');
const {QMP} = require(path.join(root, 'tools/qmp'));
const {qemuPath, sources} = require(path.join(root, 'tools/dev-run'));
const vm = require('../../tools/vm-config');
const {tool} = require('../../tools/host-tools');
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
const persistence = false;
const baseline = process.argv.includes('--baseline');
const {volume} = require(path.join(root, 'tools/test-volume'));
const cases = ['scheduler.console-latency'];
async function main(arg) {
    if (arg === '--list') { console.log(cases.join('\n') + '\n' + cases.length + ' cases'); return; }
    assert(arg, 'Pass an ordinary BuildOnly directory');
    const buildDir = path.resolve(arg), build = JSON.parse(fs.readFileSync(path.join(buildDir,'build.json')));
    if(!baseline) assert.equal(sources().sha256, build.sourceSha256, 'current source identity');
    const iso = fs.readFileSync(path.join(buildDir,'SINO.iso'));
    assert.equal(createHash('sha256').update(iso).digest('hex'), build.isoSha256);
    const directory = fs.mkdtempSync(path.join(buildDir,'scheduler-console-'));
    const fixtureDir = process.argv[3] && !process.argv[3].startsWith('--') ? path.resolve(process.argv[3]) : buildDir;
    const fixtureBuild=JSON.parse(fs.readFileSync(path.join(fixtureDir,'build.json')));
    assert.equal(sources().sha256,fixtureBuild.sourceSha256,'fixture source identity');
    const fixture=fs.readFileSync(path.join(fixtureDir,'schedload.snx'));
    assert.equal(createHash('sha256').update(fixture).digest('hex'),fixtureBuild.schedulerFixtureSha256,'fixture identity');
    if(build.ext2Candidate){require('../support/boot-fixture')(iso,buildDir,directory,{'GCMD.SNX':fixture});}else{
    const layout=require('../../tools/boot-layout');
    const manifest=JSON.parse(fs.readFileSync(path.join(buildDir,'boot-manifest.json')));
    const file=manifest.files.find(f=>f.name==='GCMD.SNX'); assert(file);
    const bytes=layout.BOOT_CLUSTER_SECTORS*512;
    assert(fixture.length<=file.clusters.length*bytes,'fixture fits existing file allocation');
    const boot=iso.readUInt32LE(iso.readUInt32LE(17*2048+71)*2048+40)*2048;
    const rootSector=layout.BOOT_RESERVED_SECTORS+2*layout.BOOT_FAT_SECTORS;
    const dataSector=rootSector+layout.BOOT_ROOT_ENTRIES/16;
    for(let i=0;i<file.clusters.length;++i) {
      const offset=boot+(dataSector+(file.clusters[i]-2)*layout.BOOT_CLUSTER_SECTORS)*512;
      iso.fill(0,offset,offset+bytes); if(i*bytes<fixture.length) fixture.copy(iso,offset,i*bytes,Math.min(fixture.length,(i+1)*bytes));
    }
    let found=false;
    for(let i=0;i<layout.BOOT_ROOT_ENTRIES;++i) {
      const offset=boot+rootSector*512+i*32;
      if(iso.subarray(offset,offset+11).toString()==='GCMD    SNX') { iso.writeUInt32LE(fixture.length,offset+28); found=true; break; }
    }
    assert(found,'private fixture directory entry');
    }
    fs.writeFileSync(path.join(directory,'SINO.iso'), iso);
    if(build.ext2Candidate)fs.copyFileSync(path.join(buildDir,'empty-data.ext2'),path.join(directory,'data.img'));else{const disk = fs.openSync(path.join(directory,'data.img'),'wx'); fs.ftruncateSync(disk,16*1024*1024);fs.closeSync(disk);}
    const server = net.createServer();await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
    const port = server.address().port;await new Promise(resolve=>server.close(resolve));
    const exe = qemuPath();let firmware=path.join(path.dirname(exe),'share');
    if(fs.existsSync(path.join(firmware,'qemu','bios-256k.bin'))) firmware=path.join(firmware,'qemu');
    let child, stopped, error, q;
    function launch() {
    error = null;
    const stderr = fs.openSync(path.join(directory,'qemu-stderr.log'),'a');
    child = spawn(exe,['-L',firmware,'-machine','pc','-accel','tcg',...vm.args(),'-vga','std',
        '-nic','none','-display','none','-serial','none','-monitor','none','-no-reboot',
        '-drive','file=SINO.iso,format=raw,media=cdrom,if=ide,index=2,readonly=on',
        '-drive','file=data.img,format=raw,if=ide,index=0','-boot','order=d',
        '-debugcon','file:kernel.log','-global','isa-debugcon.iobase=0xe9',
        '-qmp',`tcp:127.0.0.1:${port},server=on,wait=off`],{cwd:directory,windowsHide:true,stdio:['ignore','ignore',stderr]});
    fs.closeSync(stderr);
    child.on('error',e=>error=e);
    stopped = new Promise(resolve=>child.once('close',resolve));
    }
    async function stop() {
        if(q){q.close();q=null;}
        if(child&&child.pid&&child.exitCode===null)child.kill();
        if(stopped)await stopped;
    }
    launch();
    const report={result:'FAIL',buildId:build.buildId,cases:[]};
    const log=()=>fs.existsSync(path.join(directory,'kernel.log'))?fs.readFileSync(path.join(directory,'kernel.log'),'utf8'):'';
    async function until(fn,label,timeout=20000){const end=Date.now()+timeout;while(true){
        if(error)throw error;assert(child.exitCode===null && !/KERNEL PANIC|USER PROBE FAIL/.test(log()),'guest failed');
        if(await fn())return;assert(Date.now()<end,'Timeout: '+label);await sleep(50);
    }}
    async function guestMemory(address, length, filename) {
        const file=path.join(directory,filename);
        await q.hmp(`pmemsave 0x${address.toString(16)} ${length} "${file.replaceAll('\\','/')}"`);
        const bytes=fs.readFileSync(file);
        assert.equal(bytes.length,length);
        return bytes;
    }
    async function screen(){const b=await guestMemory(0xb8000,4000,'vga.bin');
        assert(Array.from({length:2000},(_,i)=>b[i*2+1]).every(a=>a===7),'monochrome VGA');return Array.from({length:25},(_,y)=>Array.from({length:80},(_,x)=>String.fromCharCode(b[(y*80+x)*2])).join('').trimEnd()).join('\n').trimEnd();}
    async function key(...codes){await q.call('send-key',{keys:codes.map(data=>({type:'qcode',data})),'hold-time':15});await sleep(65);}
    async function type(text){const codes={' ':'spc','\n':'ret','.':'dot','/':'slash','-':'minus',';':'semicolon',"'":'apostrophe','\\':'backslash'};
        for(const c of text){if(c==='>')await key('shift','dot');else await key(codes[c]||c);}}
    async function command(text,expected){await type(text+'\n');await until(async()=>{const s=await screen();return s.includes(expected)&&s.endsWith('gsh:/ $');},text);}
    async function check(id,fn){const item={id,result:'FAIL'};report.cases.push(item);await fn();item.result='PASS';console.log('PASS '+id);}
    try {
        await until(async()=>{try{q=await new QMP(port).connect();return true;}catch{return false;}},'QMP');
        report.profile = await vm.verify(q);
        report.baseline=baseline; report.fixtureSha256=fixtureBuild.schedulerFixtureSha256;
        report.privateIsoSha256=createHash('sha256').update(iso).digest('hex');
        await until(()=>log().includes('CONSOLE SHELL ready'),'Shell ready');
        await check(cases[0],async()=> {
          await until(async()=>(await screen()).endsWith('gsh:/ $'),'prompt');
          await type(build.ext2Candidate?'echo load\n':'spin\n'); await until(async()=>(await screen()).includes('LOAD READY'),'63 compute threads ready');
          const latencies=[];
          for(let i=0;i<5;++i) {
            const begin=Date.now(); await q.call('send-key',{keys:[{type:'qcode',data:'z'}],'hold-time':15});
            await until(async()=>(await screen()).includes('z'.repeat(i+1)),'echo under compute load',5000);
            latencies.push(Date.now()-begin);
          }
          report.latencyMs=latencies;
          if(!baseline) assert.match(log(),/PROCESS trusted scheduling class=0x00000001/, 'trusted system class');
          if(!baseline) assert(Math.max(...latencies)<=500,'system-class echo within 500 ms host/QMP bound');
          await key('ctrl','c'); await until(async()=>(await screen()).endsWith('gsh:/ $'),'whole job canceled');
        });
        if(!baseline) assert.equal(sources().sha256,build.sourceSha256,'source unchanged during tests');report.result='PASS';
    } catch(e){report.error=e.stack;throw e;}
    finally{await stop();
        fs.writeFileSync(path.join(directory,'scheduler-console-report.json'),JSON.stringify(report,null,2));console.log('Report: '+directory);}
}
main(process.argv[2]).catch(e=>{console.error(e);process.exitCode=1;});
