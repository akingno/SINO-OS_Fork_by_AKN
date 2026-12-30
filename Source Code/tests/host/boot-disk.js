'use strict';
const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const {setTimeout:sleep}=require('node:timers/promises');
const {execFileSync}=require('node:child_process');
const {sources,qemuPath}=require('../../tools/dev-run');
const {generate}=require('../../tools/ext2-image');
const builder=require('../../tools/boot-image'),hash=require('../../tools/hash-file');
const names=['layout','limits','transports','sata','unplug','selection','label','truncated'];
const drive=(file,index)=>['-drive','file='+file+',format=raw,if=ide,index='+index];
function transport(kind) {
    if(kind==='ide') return require('../../tools/vm-volumes').bootArgs('PAVONIS.img');
    const args=['-drive','file=PAVONIS.img,format=raw,if=none,id=system'];
    if(kind==='sata') return [...args,'-device','ich9-ahci,id=ahci','-device','ide-hd,drive=system,bus=ahci.0,bootindex=1'];
    return [...args,'-device',(kind==='usb2'?'usb-ehci':'qemu-xhci')+',id=usb',
            '-device','usb-storage,id=stick,bus=usb.0,drive=system,bootindex=1'];
}
async function until(fn,what) {
    const stop=Date.now()+8000;
    while(!await fn()){assert(Date.now()<stop,what);await sleep(70);}
}
module.exports=async function(args,boot,demand=false,ram=false,probe=false,hp=false,remote=false,rehearse=false) {
    const group=rehearse?"rehearsal":remote?"remote":hp?"hp":probe?"probe":ram?"ram":demand?"demand":"disk";
    const extra=rehearse?require("./boot-rehearsal"):remote?require("./boot-remote"):hp?require("./boot-hp"):probe?require("./boot-probe"):ram?require("./boot-ram"):require("./boot-demand");
    const selected=(ram||demand?extra.names:names).filter(n=>rehearse || args.length===1 || args[1]==='--case='+n);
    assert(selected.length && args.length<=2);
    if(args[0]==='--list'){console.log(selected.map(n=>'boot.'+group+'.'+n).join('\n')+'\n'+selected.length+' cases');return;}
    if(rehearse)assert(args.length===2,'Expected deployment and rescue build directories');
    const dir=path.resolve(args[0]),read=name=>fs.readFileSync(path.join(dir,name));
    const build=JSON.parse(read('build.json')),mode=hp?'HpWorkspace':probe?'ProbeReadOnly':ram?'RamOnly':'Auto',filename=builder.filename(mode),image=read(filename),system=read('system.ext2');
    assert.equal(!!build.remote,remote);
    assert.equal(build.sourceSha256,sources().sha256);
    builder.verify(image,JSON.parse(read('boot-manifest.json')),mode);
    assert.equal(build.storagePolicy,mode);
    assert.equal(hash(path.join(dir,filename)),build.bootImageSha256);
    const stage=read('boot.bin'),loader=read('loader.bin'),kernel=read('kernel-normal.bin');
    const root=fs.mkdtempSync(path.join(dir,'disk-boot-'));
    const report={result:'FAIL',buildId:build.buildId,cases:[]};
    const file=path.join(root,rehearse?'boot-rehearsal-report.json':remote?'boot-remote-report.json':hp?'boot-hp-report.json':probe?'boot-probe-report.json':ram?'boot-ram-report.json':'boot-disk-report.json');
    async function run(label,kind='ide',extras=[],expect='',command=null,disk=image,options={}) {
        const folder=path.join(root,label);
        fs.mkdirSync(folder);
        const target=path.join(folder,'PAVONIS.img');
        if(options.source) fs.linkSync(options.source,target);
        else fs.writeFileSync(target,disk);
        if(options.prepare) options.prepare(folder);
        const drives=options.drives||[];
        for(const [index,bytes] of extras){
            const name='slot'+index+'.img';
            fs.writeFileSync(path.join(folder,name),bytes);
            drives.push(...drive(name,index));
        }
        const failure=!!options.error || label.startsWith('short-');
        const panic=options.panic || label==='short-system';
        const start=Date.now();
        let result;
        await boot(qemuPath(),folder,options.buildId||build.buildId,{vga:true,endpoint:options.endpoint,serial:ram,transport:options.transport||transport(kind),drives,failure,panic,memory:options.memory,async observe(q){
            async function memory(addr,size,name) {
                await q.hmp('pmemsave '+addr+' '+size+' '+name);
                return fs.readFileSync(path.join(folder,name));
            }
            async function screen(){
                const v=await memory('0xb8000',4000,'screen.bin');
                return Array.from({length:2000},(_,i)=>String.fromCharCode(v[i*2])).join('');
            }
            if(failure){
                await until(async()=> (await screen()).includes(options.error || (panic?'System partition missing':'PAVONIS loader failed')),'expected diagnostic');
                return;
            }
            const h=await memory('0x4f20',28,'handoff.bin');
            const address=h.readUInt32LE(),size=h.readUInt32LE(4);
            assert.equal(size,disk.readUInt32LE(404));
            assert.equal(h.readUInt32LE(24),kind==='ide'?2:0xffffffff);
            if(kind==='ide') assert.equal(address,0);
            else {
                assert(address>=4194304 && address+size<=1061158912);
                assert((await memory('0x'+address.toString(16),size,'loaded.ext2')).equals(disk.subarray(1048576,1048576+size)),'BIOS copy differs');
            }
            const log=()=>fs.readFileSync(path.join(folder,'kernel.log'),'utf8');
            assert(log().includes(kind==='ide'?'EXT2 ATA demand root':'EXT2 BIOS memory root'));
            // USB firmware may reserve an additional page. Account for the
            // actual E820 map independently before comparing pool sizes.
            const map=await memory('0x4f00',1024,'map.bin'),usable=new Uint8Array(1048576);
            for(const pass of [1,0]) for(let i=0;i<map.readUInt16LE();i++){
                const at=256+i*24,base=map.readBigUInt64LE(at),end=base+map.readBigUInt64LE(at+8);
                if(!(map.readUInt32LE(at+20)&1) || (map.readUInt32LE(at+16)===1)!==!!pass) continue;
                usable.fill(pass,Number((base+(pass?4095n:0n))/4096n),Number((end+(pass?0n:4095n))/4096n));
            }
            const available=usable.subarray(1024).reduce((a,b)=>a+b,0);
            const stats=(await q.call('query-blockstats')).find(b=>b.device==='pavonis-volume-2');
            result={ms:Date.now()-start,pages:Number(log().match(/PAGE watermarks total=(0x[0-9a-f]+)/i)[1]),bytes:stats?.stats.rd_bytes};
            result.adjusted=result.pages-available;
            await until(async()=>{const text=await screen();return text.includes('pvsh:~ $')&&text.includes(expect);},'missing screen text '+expect);
            if(label==='unplug'){
                await q.call('device_del',{id:'stick'});
                await until(async()=>!(await q.hmp('info qtree')).includes('id "stick"'),'USB device retained');
            }
            async function type(input){
                for(const c of input+'\n'){
                    const data=({' ':'spc','\n':'ret','-':'minus','.':'dot','/':'slash'})[c]||c;
                    await q.call('send-key',{keys:[{type:'qcode',data}],'hold-time':15});
                    await sleep(65);
                }
            }
            async function execute(input,output){
                await type(input);
                await until(async()=>{const s=await screen();return s.includes(output)&&s.trimEnd().endsWith('pvsh:~ $');},'program result '+output);
            }
            if(command) await execute(...command);
            if(options.observe) await options.observe({q,log,until,screen,execute,type,memory});
        }});
        if(!options.source) assert(fs.readFileSync(target).equals(disk),'boot disk changed');
        for(const [index,bytes,writable] of extras) {
            const changed=!fs.readFileSync(path.join(folder,'slot'+index+'.img')).equals(bytes);
            assert.equal(changed,!!writable,'unexpected write state of IDE '+index);
        }
        return result;
    }
    const tests=ram||demand?extra.tests({run,read,image,dir,root,report,build,rescue:args[1]}):{
        layout(){
            assert.equal(stage.length,512);assert.equal(image.readUInt16LE(510),0xaa55);
            assert.equal(stage.toString('ascii',384,392),'PAVOHD01');
            assert(stage.subarray(392,510).every(x=>x===0));
            assert(image.subarray(0,392).equals(stage.subarray(0,392)));
            assert.equal(image[446],128);assert.equal(image[450],131);
            assert.equal(image.readUInt32LE(454),2048);assert.equal(image.readUInt32LE(458)*512,system.length);
            assert.equal(image.readUInt32LE(400),2048);assert.equal(image.readUInt32LE(404),system.length);
            assert(image.subarray(408,424).equals(system.subarray(1128,1144)));
            assert(image.subarray(1048576).equals(system));
            assert.equal(system.readUInt32LE(1048),2);
            assert(image.subarray(512,4608).equals(loader));
            assert.equal(image.readUInt32LE(392),9);assert.equal(image.readUInt32LE(396),kernel.length);
            assert(image.subarray(4608,4608+kernel.length).equals(kernel));
        },
        limits(){
            const out=path.join(root,'repeat.img');
            assert(builder.publish(out,stage,loader,kernel,system).equals(image));
            assert.throws(()=>builder.publish(out,stage,loader,Buffer.alloc(380*1024+1),system),/380 KiB/);
            assert(!fs.existsSync(out));
        },
        async transports(){
            // selection starts a bare IDE disk and unplug boots USB 3.
            // Both run the same handoff and image checks before their own assertions.
            if (!selected.includes('selection')) await run('ide','ide');
            await run('usb2','usb2');
            if (!selected.includes('unplug')) await run('usb3','usb3');
        },
        sata:()=>run('sata','sata'),
        unplug:()=>run('unplug','usb3',[],'',['cat /boot/about.txt','See /boot/kernel.txt']),
        async selection(){
            await run('alone','ide',[],'Data disk missing');
            const other=require('../support/boot-fixture')(image,dir,root,{'ABOUT.TXT':Buffer.from('different build')});
            const foreign=read('empty-data.ext2');foreign.write('ELSE',1144);
            const data=read('empty-data.ext2');
            await run('mixed','ide',[[0,other],[1,foreign],[3,data,true]],'read-write',['touch marker','pvsh:~ $ touch marker']);
            await run('ambiguous','ide',[[0,data],[3,data]],'Multiple PAVONIS data volumes IDE0 IDE3');
        },
        async label(){
            const fresh=path.join(root,'fresh.img');
            execFileSync('powershell.exe',['-NoProfile','-ExecutionPolicy','Bypass','-File',path.join(dir,'new-data.ps1'),'-Image',fresh,'-SizeMiB','16'],{windowsHide:true});
            assert.equal(fs.readFileSync(fresh).toString('ascii',1144,1148),'PAVO');
            const raw=path.join(root,'old.img');
            generate({output:raw,capacityBytes:16*1024*1024,entries:[{path:'/user/old',data:Buffer.from('preserved-record\n')}]});
            const data=fs.readFileSync(raw);data.fill(0,1144,1160);
            await run('unlabelled','ide',[[0,data]],'e2label');
            data.write('PAVO',1144);
            await run('labelled','ide',[[0,data]],'read-write',['cat old','preserved-record']);
        },
        async truncated(){
            await run('short-kernel','ide',[],'',null,image.subarray(0,8192));
            await run('short-system','ide',[],'',null,image.subarray(0,image.length-512));
        }
    };
    try {
        for(const name of selected){
            const item={id:'boot.'+group+'.'+name,result:'FAIL'};
            report.cases.push(item);
            await tests[name]();
            item.result='PASS';
        }
        assert.equal(sources().sha256,build.sourceSha256);
        report.result='PASS';
    } catch(e){report.error=e.stack;process.exitCode=1;}
    finally {fs.writeFileSync(file,JSON.stringify(report,null,2));console.log('Report: '+file);}
};
