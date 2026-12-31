'use strict';
const fs=require('node:fs'),assert=require('node:assert/strict'),path=require('node:path');
const {execFileSync}=require('node:child_process');
const {qemuPath}=require('../../tools/dev-run');
const {generate}=require('../../tools/ext2-image');
const fixtureSerial=exports.fixtureSerial='PAVO-PRIVATE-TEST';
exports.names=['absent','serial','layout','uuid','dirty','label','partial','raw','workspace','legacy','write-error','flush-error'];
const uuid='36801d74b8454b93a92f39c96308216a';
function create(cwd,name) {
    function tool(exe,args) {
        execFileSync(path.join(path.dirname(qemuPath()),exe+'.exe'),args,{cwd,windowsHide:true});
    }
    tool('qemu-img',['create','-f','qcow2','private.qcow2','512110190592']);
    const mbr=Buffer.alloc(512);
    mbr[446]=128;mbr[450]=mbr[466]=131;mbr.writeUInt16LE(0xaa55,510);
    mbr.writeUInt32LE(2048,454);mbr.writeUInt32LE(2097152-2048,458);
    mbr.writeUInt32LE(2097152,470);mbr.writeUInt32LE(name==='layout'?2097151:2097152,474);
    fs.writeFileSync(path.join(cwd,'mbr'),mbr);
    const file=path.join(cwd,'data');
    if(['raw','partial','write-error','flush-error'].includes(name)) {
        const b=Buffer.alloc(name==='partial'?18*512:512);if(name==='partial')b[17*512]=1;b.write('PAVO-RAW-'+uuid);fs.writeFileSync(file,b);
    } else {
        generate({output:file,capacityBytes:16777216,entries:[{path:'/user/origin',data:Buffer.from('persisted\n')},
            ...(name==='install-full'?[{path:'/user/reserved',data:Buffer.alloc(16040*1024)}]:[])]});
        const fd=fs.openSync(file,'r+');
        if(name!=='uuid')fs.writeSync(fd,Buffer.from(uuid,'hex'),0,16,1128);
        if(name==='label')fs.writeSync(fd,Buffer.from('PAVOX'),0,5,1144);
        if(name==='legacy')fs.writeSync(fd,Buffer.from('SINO'),0,4,1144);
        if(name==='dirty')fs.writeSync(fd,Buffer.alloc(2),0,2,1082);
        fs.closeSync(fd);
    }
    tool('qemu-io',['-f','qcow2','-c','write -s mbr 0 512','-c','write -P 71 1048576 512',
        '-c','write -s data 1073741824 '+fs.statSync(file).size,'private.qcow2']);
}
exports.create=create;
exports.tests=({run,root,image})=>Object.fromEntries(exports.names.map(name=>[name,async()=>{
    const fault=name.endsWith('-error');
    const writable=name==='workspace', raw=name==='raw', absent=name==='absent';
    for(let round=0;round<((raw||writable)?2:1);round++) {
        await run(name+round,'usb',[],writable?'read-write':'read-only',null,image,{
            prepare(folder){
                if(absent)return;
                if(fault)fs.writeFileSync(path.join(folder,'fault.ini'),'[inject-error]\nevent = "'+(name==='write-error'?'write_aio':'flush_to_disk')+'"\nerrno = "5"\nonce = "on"\n');
                if(!round)create(folder,name);
                else fs.copyFileSync(path.join(root,name+'0','private.qcow2'),path.join(folder,'private.qcow2'));
            },
            drives:absent?[]:['-drive','file='+(fault?'blkdebug:fault.ini:':'')+'private.qcow2,format=qcow2,if=none,id=fixture,werror=report',
                '-device','ide-hd,drive=fixture,bus=ide.0,model=P3-512,serial='+(name==='serial'?'WRONG':fixtureSerial)],
            async observe({log,q,execute,type,screen,until}){
                assert(log().includes('PAVONIS storage=HpWorkspace'));
                const why={dirty:['HP P2 unclean','Data disk damaged or unclean'],
                    legacy:['HP P2 invalid label','P2 data label rejected'],
                    label:['HP P2 invalid label','P2 data label rejected'],
                    uuid:['HP P2 UUID mismatch','Data disk identity, layout or format rejected']}[name];
                if(why){
                    assert(log().includes(why[0]),why[0]);
                    assert((await screen()).includes(why[1]),why[1]);
                }
                if(raw)assert(log().includes(round?'HP RAW cold read PASS':'HP RAW flushed'));
                if(writable) {
                    await execute('cat origin','persisted');
                    if(!round)await execute('mkdir cold','mkdir cold');
                    await execute('ls','cold');
                }
                if(!absent) {
                    const {stats}=(await q.call('query-blockstats')).find(b=>b.device==='fixture');
                    if(fault)assert(log().includes('HP RAW not prepared or incomplete'));
                    else if(writable || (raw&&!round)) {
                        assert(stats.flush_operations>0);
                        if(!round)assert(stats.wr_operations>0);
                    } else assert.equal(stats.wr_operations,0);
                }
                await type('exit');
                const result=fault?'HP STOP FAILED':'HP SAFE TO POWER OFF';
                await until(async()=>log().includes(result) && (await screen()).includes(result) &&
                    fs.readFileSync(path.join(root,name+round,'serial.bin'),'ascii').includes(result),result);
            }
        });
    }
}]));
