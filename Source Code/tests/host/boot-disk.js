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
    if(kind==='ide') return require('../../tools/vm-volumes').bootArgs('SINO.img');
    const args=['-drive','file=SINO.img,format=raw,if=none,id=system'];
    if(kind==='sata') return [...args,'-device','ich9-ahci,id=ahci','-device','ide-hd,drive=system,bus=ahci.0,bootindex=1'];
    return [...args,'-device',(kind==='usb2'?'usb-ehci':'qemu-xhci')+',id=usb',
            '-device','usb-storage,id=stick,bus=usb.0,drive=system,bootindex=1'];
}
async function until(fn,what) {
    const stop=Date.now()+8000;
    while(!await fn()){assert(Date.now()<stop,what);await sleep(70);}
}
module.exports=async function(args,boot) {
    const selected=names.filter(n=>args.length===1 || args[1]==='--case='+n);
    assert(selected.length && args.length<=2);
    if(args[0]==='--list'){console.log(selected.map(n=>'boot.disk.'+n).join('\n')+'\n'+selected.length+' cases');return;}
    const dir=path.resolve(args[0]),read=name=>fs.readFileSync(path.join(dir,name));
    const build=JSON.parse(read('build.json')),image=read('SINO.img'),system=read('system.ext2');
    assert.equal(build.sourceSha256,sources().sha256);
    assert.equal(hash(path.join(dir,'SINO.img')),build.bootImageSha256);
    const stage=read('boot.bin'),loader=read('loader.bin'),kernel=read('kernel-normal.bin');
    const root=fs.mkdtempSync(path.join(dir,'disk-boot-'));
    const report={result:'FAIL',buildId:build.buildId,cases:[]};
    const file=path.join(root,'boot-disk-report.json');
    async function run(label,kind='ide',extras=[],expect='',command=null,disk=image) {
        const folder=path.join(root,label);
        fs.mkdirSync(folder);
        fs.writeFileSync(path.join(folder,'SINO.img'),disk);
        const drives=[];
        for(const [index,bytes] of extras){
            const name='slot'+index+'.img';
            fs.writeFileSync(path.join(folder,name),bytes);
            drives.push(...drive(name,index));
        }
        const failure=disk!==image;
        await boot(qemuPath(),folder,build.buildId,{transport:transport(kind),drives,failure,async observe(q){
            async function memory(addr,size,name) {
                await q.hmp('pmemsave '+addr+' '+size+' '+name);
                return fs.readFileSync(path.join(folder,name));
            }
            async function screen(){
                const v=await memory('0xb8000',4000,'screen.bin');
                return Array.from({length:2000},(_,i)=>String.fromCharCode(v[i*2])).join('');
            }
            if(failure){assert.match(await screen(),/SINO loader failed/);return;}
            assert((await memory('0x200000',system.length,'loaded.ext2')).equals(system),'BIOS copy differs');
            await until(async()=>{const text=await screen();return text.includes('gsh:/ $')&&text.includes(expect);},'missing screen text '+expect);
            if(label==='unplug'){
                await q.call('device_del',{id:'stick'});
                await until(async()=>!(await q.hmp('info qtree')).includes('id "stick"'),'USB device retained');
            }
            if(command){
                const [input,output]=command;
                for(const c of input+'\n'){
                    const data=({' ':'spc','\n':'ret','.':'dot','/':'slash'})[c]||c;
                    await q.call('send-key',{keys:[{type:'qcode',data}],'hold-time':15});
                    await sleep(65);
                }
                await until(async()=>{const s=await screen();return s.includes(output)&&s.trimEnd().endsWith('gsh:/ $');},'program result '+output);
            }
        }});
        assert(fs.readFileSync(path.join(folder,'SINO.img')).equals(disk),'boot disk changed');
        for(const [index,bytes,writable] of extras) {
            const changed=!fs.readFileSync(path.join(folder,'slot'+index+'.img')).equals(bytes);
            assert.equal(changed,!!writable,'unexpected write state of IDE '+index);
        }
    }
    const tests={
        layout(){
            assert.equal(stage.length,512);assert.equal(image.readUInt16LE(510),0xaa55);
            assert.equal(stage.toString('ascii',384,392),'SINOHD01');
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
        async transports(){for(const k of ['ide','usb2','usb3'])await run(k,k);},
        sata:()=>run('sata','sata'),
        unplug:()=>run('unplug','usb3',[],'',['cat /boot/about.txt','See /boot/kernel.txt']),
        async selection(){
            await run('alone','ide',[],'Data disk missing');
            const other=require('../support/boot-fixture')(image,dir,root,{'ABOUT.TXT':Buffer.from('different build')});
            const foreign=read('empty-data.ext2');foreign.write('ELSE',1144);
            const data=read('empty-data.ext2');
            await run('mixed','ide',[[0,other],[1,foreign],[3,data,true]],'read-write',['touch marker','gsh:/ $ touch marker']);
            await run('ambiguous','ide',[[0,data],[3,data]],'Multiple SINO data volumes IDE0 IDE3');
        },
        async label(){
            const fresh=path.join(root,'fresh.img');
            execFileSync('powershell.exe',['-NoProfile','-ExecutionPolicy','Bypass','-File',path.join(dir,'new-data.ps1'),'-Image',fresh,'-SizeMiB','16'],{windowsHide:true});
            assert.equal(fs.readFileSync(fresh).toString('ascii',1144,1148),'SINO');
            const raw=path.join(root,'old.img');
            generate({output:raw,capacityBytes:16*1024*1024,entries:[{path:'/user/old',data:Buffer.from('preserved-record\n')}]});
            const data=fs.readFileSync(raw);data.fill(0,1144,1160);
            await run('unlabelled','ide',[[0,data]],'e2label');
            data.write('SINO',1144);
            await run('labelled','ide',[[0,data]],'read-write',['cat old','preserved-record']);
        },
        async truncated(){
            await run('short-kernel','ide',[],'',null,image.subarray(0,8192));
            await run('short-system','ide',[],'',null,image.subarray(0,image.length-512));
        }
    };
    try {
        for(const name of selected){
            const item={id:'boot.disk.'+name,result:'FAIL'};
            report.cases.push(item);
            await tests[name]();
            item.result='PASS';
        }
        assert.equal(sources().sha256,build.sourceSha256);
        report.result='PASS';
    } catch(e){report.error=e.stack;process.exitCode=1;}
    finally {fs.writeFileSync(file,JSON.stringify(report,null,2));console.log('Report: '+file);}
};
