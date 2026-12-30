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
const cases = ['scheduler.console-latency'];
async function main(arg) {
    if (arg === '--list') { console.log(cases.join('\n') + '\n' + cases.length + ' cases'); return; }
    assert(arg, 'Pass an ordinary BuildOnly directory');
    const buildDir = path.resolve(arg), build = JSON.parse(fs.readFileSync(path.join(buildDir,'build.json')));
    if(!baseline) assert.equal(sources().sha256, build.sourceSha256, 'current source identity');
    let bootDisk = fs.readFileSync(path.join(buildDir,'PAVONIS.img'));
    assert.equal(createHash('sha256').update(bootDisk).digest('hex'), build.bootImageSha256);
    const directory = fs.mkdtempSync(path.join(buildDir,'scheduler-console-'));
    const fixtureDir = process.argv[3] && !process.argv[3].startsWith('--') ? path.resolve(process.argv[3]) : buildDir;
    const fixtureBuild=JSON.parse(fs.readFileSync(path.join(fixtureDir,'build.json')));
    assert.equal(sources().sha256,fixtureBuild.sourceSha256,'fixture source identity');
    const fixture=fs.readFileSync(path.join(fixtureDir,'schedload.xqtb'));
    assert.equal(createHash('sha256').update(fixture).digest('hex'),fixtureBuild.schedulerFixtureSha256,'fixture identity');
    bootDisk=require('../support/boot-fixture')(bootDisk,buildDir,directory,{'GCMD.XQTB':fixture});
    fs.writeFileSync(path.join(directory,'PAVONIS.img'), bootDisk);
    fs.copyFileSync(path.join(buildDir,'empty-data.ext2'),path.join(directory,'data.img'));
    const server = net.createServer();await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
    const port = server.address().port;await new Promise(resolve=>server.close(resolve));
    const exe = qemuPath();let firmware=path.join(path.dirname(exe),'share');
    if(fs.existsSync(path.join(firmware,'qemu','bios-256k.bin'))) firmware=path.join(firmware,'qemu');
    let child, stopped, error, q;
    function launch() {
    error = null;
    const stderr = fs.openSync(path.join(directory,'qemu-stderr.log'),'a');
    child = spawn(exe,['-L',firmware,'-machine','pc','-accel','tcg',...vm.args(),'-vga','cirrus',
        '-nic','none','-display','none','-serial','none','-monitor','none','-no-reboot',
        ...require('../../tools/vm-volumes').bootArgs('PAVONIS.img'),
        '-drive','file=data.img,format=raw,if=ide,index=0',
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
        // Default pvsh palette, start-up lettering (2, 9, 10) and an unstyled load worker.
        for(let i=1;i<b.length;i+=2) assert([2,7,9,10,11,12,14].includes(b[i]),'unexpected VGA attribute');
        return Array.from({length:25},(_,y)=>Array.from({length:80},(_,x)=>String.fromCharCode(b[(y*80+x)*2])).join('').trimEnd()).join('\n').trimEnd();}
    async function key(...codes){await q.call('send-key',{keys:codes.map(data=>({type:'qcode',data})),'hold-time':15});await sleep(65);}
    async function type(text){const codes={' ':'spc','\n':'ret','.':'dot','/':'slash','-':'minus',';':'semicolon',"'":'apostrophe','\\':'backslash'};
        for(const c of text){if(c==='>')await key('shift','dot');else await key(codes[c]||c);}}
    async function command(text,expected){await type(text+'\n');await until(async()=>{const s=await screen();return s.includes(expected)&&s.endsWith('pvsh:~ $');},text);}
    async function check(id,fn){const item={id,result:'FAIL'};report.cases.push(item);await fn();item.result='PASS';console.log('PASS '+id);}
    try {
        await until(async()=>{try{q=await new QMP(port).connect();return true;}catch{return false;}},'QMP');
        report.profile = await vm.verify(q);
        report.baseline=baseline; report.fixtureSha256=fixtureBuild.schedulerFixtureSha256;
        report.privateImageSha256=createHash('sha256').update(bootDisk).digest('hex');
        await until(()=>log().includes('CONSOLE SHELL ready'),'Shell ready');
        await check(cases[0],async()=> {
          await until(async()=>(await screen()).endsWith('pvsh:~ $'),'prompt');
          await type('echo load\n'); await until(async()=>(await screen()).includes('LOAD READY'),'63 compute threads ready');
          const latencies=[];
          for(let i=0;i<5;++i) {
            const begin=Date.now(); await q.call('send-key',{keys:[{type:'qcode',data:'z'}],'hold-time':15});
            await until(async()=>(await screen()).includes('z'.repeat(i+1)),'echo under compute load',5000);
            latencies.push(Date.now()-begin);
          }
          report.latencyMs=latencies;
          if(!baseline) assert.match(log(),/PROCESS trusted scheduling class=0x00000001/, 'trusted system class');
          if(!baseline) assert(Math.max(...latencies)<=500,'system-class echo within 500 ms host/QMP bound');
          await key('ctrl','c'); await until(async()=>(await screen()).endsWith('pvsh:~ $'),'whole job canceled');
        });
        if(!baseline) assert.equal(sources().sha256,build.sourceSha256,'source unchanged during tests');report.result='PASS';
    } catch(e){report.error=e.stack;throw e;}
    finally{await stop();
        assert(fs.readFileSync(path.join(directory,"PAVONIS.img")).equals(bootDisk),"boot disk changed");
        fs.writeFileSync(path.join(directory,'scheduler-console-report.json'),JSON.stringify(report,null,2));console.log('Report: '+directory);}
}
main(process.argv[2]).catch(e=>{console.error(e);process.exitCode=1;});
