'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path');
const {fixtureSerial}=require('./boot-hp');
const {target}=require('./boot-remote');
const {fixture,read,access,inspect}=require('./rehearsal-disk');
const {plan,sha,p1,p2,end,capacity,uuid}=require('../../tools/hardware/system-plan');
const builder=require('../../tools/boot-image');
const failures={
    identity:[{identity:'other'},/target identity/],
    geometry:[{logical:4096},/target identity/],
    capacity:[{bytes:capacity-512},/target identity/],
    layout:[s=>s.mbr.writeUInt32LE(p2/512+1,470),/partition layout/],
    dirty:[s=>s.sb.writeUInt16LE(2,58),/P2 geometry/],
    uuid:[s=>s.sb[104]^=1,/P2 identity/],
    label:[s=>s.sb[120]^=1,/P2 identity/],
    oversized:[s=>s.image.writeUInt32LE(p2-p1+4096,404),/system exceeds/],
    tampered:[s=>s.image[512]^=1,/build identity/],
    missing:[{backup:null},/missing or mismatched/],
    stale:[{p2Hash:'0'.repeat(64)},/missing or mismatched/]
};
exports.names=['baseline',...Object.keys(failures),'deploy','installed','interrupt','rescue','recover','recovered'];
exports.tests=context=>{
    const {root,build,report,image,rescue}=context;
    function source(dir,meta){
        const manifest=JSON.parse(fs.readFileSync(path.join(dir,'boot-manifest.json')));
        const bytes=fs.readFileSync(path.join(dir,'PAVONIS-hp.img'));
        builder.verify(bytes,manifest,'HpWorkspace');
        assert.equal(sha(bytes),meta.bootImageSha256);
        assert.equal(meta.sourceSha256,build.sourceSha256);
        assert(meta.remote && meta.debugLog && meta.serialLog);
        return {image:bytes,manifest,build:meta};
    }
    const file='/home/user/hp146.bin',sample=Buffer.alloc(4097);
    for(let i=0;i<sample.length;i++)sample[i]=i;
    sample.write('\nLDR ENTER\n!PAVONIS EMERGENCY\nKERNEL PANIC\n',700);
    assert.equal(sha(sample),'4b7be1fe8438344436c9a32de218d0028dbd4692187a2c79f176f2d7208d6649');
    let disks,base,backup,restore,normal,broken,usb,system;
    report.boots=[];
    async function boot(label,disk,media,install=false){
        const plugged=media===usb;
        const options={
            prepare:null,
            drives:['-drive','file=../'+path.basename(disk)+',format=raw,if=none,id=fixture',
                '-device','ide-hd,drive=fixture,bus=ide.0,model=P3-512,serial='+fixtureSerial+(plugged?'':',bootindex=1')]
        };
        if(!plugged)Object.assign(options,{kind:'installed',transport:[]});
        await target({...context,build:media.build},label,true,async(link,{q,log})=>{
            const attached=(await q.call('query-block')).filter(b=>b.inserted).map(b=>b.device).sort();
            assert.deepEqual(attached,plugged?['fixture','system']:['fixture']);
            assert(log().includes('HP P3-512 P2 [2097152,4194304) flush confirmed'));
            assert(log().includes('EXT2 system uuid='+media.manifest.systemUuid));
            assert(log().includes('EXT2 system root ready; data status=0x00000000'));
            const item={label,attached,buildId:media.build.buildId,root:'BIOS memory',systemUuid:media.manifest.systemUuid};
            if(install){
                const result=await link.request('put',file,sample);
                assert.equal(result.r.publication,2);
                item.upload=result.r;
            }
            const preserved=await link.request('get','/home/user/preserved');
            assert(preserved.bytes.equals(Buffer.from('before migration')));
            const get=await link.request('get',file);
            assert(get.bytes.equals(sample));
            assert.equal(get.r.volume,uuid);
            item.download=get.r;report.boots.push(item);
        },media.image,options);
        assert(fs.readFileSync(path.join(root,label,'serial.bin'),'latin1').includes('HP SAFE TO POWER OFF'));
    }
    return {
        async baseline(){
            system=source(context.dir,build);
            assert(system.image.equals(image));
            usb=source(rescue,JSON.parse(fs.readFileSync(path.join(rescue,'build.json'))));
            assert.notEqual(usb.build.buildId,build.buildId,'separate rescue build required');
            assert.notEqual(sha(usb.image),sha(image));
            disks=fixture(root);
            await boot('baseline',disks.original,usb,true);
            backup=report.backup=disks.backup(disks.original,'baseline-p2');
            normal=disks.clone('normal');
            base=access(normal.file,'r',inspect);
            assert.equal(base.p2Hash,backup.sha256);
            report.geometry={capacity,logical:512,p1,p2,end,uuid,model:'P3-512',serial:fixtureSerial};
        },
        ...Object.fromEntries(Object.entries(failures).map(([name,[alter,error]])=>[name,()=>{
            const input={...system,...base,bytes:capacity,logical:512,expected:normal.expected,
                identity:normal.expected,backup,image:Buffer.from(image),mbr:Buffer.from(base.mbr),sb:Buffer.from(base.sb)};
            if(typeof alter==='function')alter(input);else Object.assign(input,alter);
            assert.throws(()=>plan(input),error);
            assert.equal(normal.writes.length,0);
        }])),
        deploy(){
            report.deployment=disks.deploy(normal,system,backup);
        },
        async installed(){
            await boot('installed',normal.file,system);
        },
        interrupt(){
            broken=disks.clone('interrupted');
            report.interrupted=disks.deploy(broken,system,backup,true);
            assert.equal(broken.writes.length,1);
        },
        async rescue(){
            await boot('rescue',broken.file,usb);
            restore=report.rescueBackup=disks.backup(broken.file,'rescue-p2');
        },
        recover(){
            report.recovery=disks.deploy(broken,system,restore);
            assert.deepEqual(report.recovery.ranges,report.deployment.ranges);
        },
        async recovered(){
            await boot('recovered',broken.file,system);
            for(const disk of [normal,broken])access(disk.file,'r',fd=>{
                const state=inspect(fd);
                assert(state.mbr.subarray(440).equals(base.mbr.subarray(440)));
                assert(read(fd,p1,image.length-p1).equals(image.subarray(p1)));
            });
        }
    };
};
