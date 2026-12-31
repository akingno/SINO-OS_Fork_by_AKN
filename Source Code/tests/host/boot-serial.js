'use strict';
const assert=require('node:assert/strict'), fs=require('node:fs'),path=require('node:path');
const {execFileSync}=require('node:child_process');
const {setTimeout:sleep}=require('node:timers/promises');
const {sources,qemuPath}=require('../../tools/dev-run');
const {hostCompile}=require('../../tools/host-tools');
const hash=require('../../tools/hash-file');
const capture=require('../../tools/hardware/capture');
const names=['uart','replay','markers','absent','loader-error','panic','identity'];

module.exports=async function(args,boot){
    assert.equal(args.length,1);
    if(args[0]==='--list'){
        console.log(names.map(n=>'boot.serial.'+n).join('\n')+'\n'+names.length+' cases');
        return;
    }
    const dir=path.resolve(args[0]), build=JSON.parse(fs.readFileSync(path.join(dir,'build.json')));
    assert(build.serialLog);
    assert.equal(build.sourceSha256,sources().sha256);
    assert.equal(hash(path.join(dir,'PAVONIS.img')),build.bootImageSha256);
    const root=fs.mkdtempSync(path.join(dir,'serial-boot-'));
    const report={buildId:build.buildId,result:'FAIL',cases:[]};
    const reportFile=path.join(root,'serial-report.json');
    const image=fs.readFileSync(path.join(dir,'PAVONIS.img'));
    const replay=(file,name)=>{
        const output=path.join(root,name);
        execFileSync('powershell.exe',['-NoProfile','-ExecutionPolicy','Bypass','-File',
            path.resolve(__dirname,'../../../serial.ps1'),'-BuildDirectory',dir,'-RunDirectory',output,
            '-Replay',file],{timeout:30000,windowsHide:true});
        assert.deepEqual(fs.readFileSync(path.join(output,'serial.bin')),fs.readFileSync(file));
        return JSON.parse(fs.readFileSync(path.join(output,'analysis.json')));
    };
    async function run(name,disk,options={}){
        const folder=path.join(root,name);
        fs.mkdirSync(folder);
        fs.writeFileSync(path.join(folder,'PAVONIS.img'),disk);
        const serial=path.join(folder,'serial.bin');
        await boot(qemuPath(),folder,build.buildId,{serial:true,drives:[],...options,async observe(){
            if(options.serial===false)return;
            const end=Date.now()+5000;
            const last=options.panic?' trace: ':options.failure?'PAVONIS loader failed':'CONSOLE SHELL ready\n';
            while(!fs.readFileSync(serial,'utf8').includes(last)){
                assert(Date.now()<end,'Missing serial marker: '+last);
                await sleep(30);
            }
        }});
        return folder;
    }
    const tests={
        uart(){
            const exe=path.join(root,'uart.exe');
            execFileSync(...hostCompile([path.join(__dirname,'test-serial-log.cpp'),'-O2','-o',exe]),{windowsHide:true});
            execFileSync(exe,[],{timeout:5000,windowsHide:true});
        },
        replay(){
            const file=path.join(root,'sample.bin');
            const id='PAVONIS BUILD ID: '+build.buildId+'\n';
            fs.writeFileSync(file,Buffer.concat([Buffer.alloc(4095,65),Buffer.from('\r\n\n'+id+'LDR ENTER\n'+id+'tail'),Buffer.from([255])]));
            const result=replay(file,'fragmented');
            assert.equal(result.boots.length,2);
            const text=fs.readFileSync(path.join(root,'fragmented','serial.txt'),'utf8');
            assert(text.includes('partial] tail\\xff'));
            assert(!text.includes('\r'));
            assert.throws(()=>capture.prepare(dir,path.join(root,'fragmented')),/EEXIST/);
        },
        async markers(){
            const folder=await run('normal',image);
            const log=fs.readFileSync(path.join(folder,'serial.bin'),'utf8');
            assert.match(log,/LDR ENTER\nLDR MAP\nLDR LOAD\n(?:VBE: skipped modes exceeding cell or mapping limits\r\n)?LDR JUMP\nKERNEL ENTER\n/);
            const e9=fs.readFileSync(path.join(folder,'kernel.log'),'utf8');
            for(const marker of ['PAVONIS '+build.version+' native 32-bit kernel entered','PAVONIS BUILD ID: '+build.buildId,'TIMER IRQ0 delivered','EXT2 system root ready','PAVONIS CLI ready','CONSOLE SHELL ready'])
                assert(log.includes(marker)&&e9.includes(marker),marker);
        },
        async absent(){
            const folder=await run('without-uart',image,{serial:false});
            assert(!fs.existsSync(path.join(folder,'serial.bin')));
        },
        async 'loader-error'(){
            const folder=await run('loader-failure',image.subarray(0,8192),{failure:true});
            assert(!fs.readFileSync(path.join(folder,'serial.bin'),'utf8').includes('KERNEL ENTER'));
        },
        async panic(){
            const damaged=Buffer.from(image);
            damaged[408]^=1; // MBR handoff UUID only. Keep the exact same kernel and symbols.
            const folder=await run('panic-vm',damaged,{failure:true,panic:true});
            const file=path.join(folder,'serial.bin');
            const log=fs.readFileSync(file,'utf8');
            assert.match(log,/!PAVONIS EMERGENCY\n\[PANIC\] kernel halt caller=0x[0-9A-F]{8}\b/);
            const result=replay(file,'panic-analysis');
            assert.equal(result.crashes.length,1);
            assert.match(result.crashes[0].decoded||'',/initialize_startup/);
            assert.match(result.crashes[0].decoded,/startup\.cpp:\d+/);
        },
        identity(){
            const folder=path.join(root,'unmatched');
            capture.prepare(dir,folder);
            const raw=Buffer.from('PAVONIS BUILD ID: old\nKERNEL PANIC: test\n trace: 0x00011000\n');
            fs.writeFileSync(path.join(folder,'serial.bin'),raw);
            const events=Array.from(raw,(_,offset)=>({kind:'data',ms:offset,bytes:1,offset}));
            events.push({kind:'disconnect',offset:raw.length,ms:raw.length});
            fs.writeFileSync(path.join(folder,'events.jsonl'),events.map(e=>JSON.stringify(e)).join('\n'));
            assert.match(capture.analyze(folder).crashes[0].error,/Build ID/);
            const saved=path.join(root,'panic-analysis');
            const copy=path.join(root,'wrong-symbols');
            fs.cpSync(saved,copy,{recursive:true});
            fs.writeFileSync(path.join(copy,'kernel-normal.exe'),'wrong');
            assert.match(capture.analyze(copy).crashes[0].error,/symbols/);
        }
    };
    try {
        for(const name of names){
            const item={id:'boot.serial.'+name,result:'FAIL'};
            report.cases.push(item);
            await tests[name]();
            item.result='PASS';
        }
        assert.equal(build.sourceSha256,sources().sha256);
        report.result='PASS';
    } catch(error){report.error=error.stack;process.exitCode=1;}
    finally {fs.writeFileSync(reportFile,JSON.stringify(report,null,2));console.log('Report: '+reportFile);}
};
