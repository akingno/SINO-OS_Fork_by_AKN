'use strict';
// Offline layout validation only. No device paths, filesystem access or writes.
const assert=require('node:assert/strict'),crypto=require('node:crypto');
const {verify}=require('../boot-image');
const {BOOT_LOADER_BYTES,BOOT_SYSTEM_START_SECTOR,BOOT_DATA_OFFSET}=require('../boot-layout');
const sector=512,p1=BOOT_SYSTEM_START_SECTOR*sector,p2=BOOT_DATA_OFFSET,end=2*p2;
const capacity=512110190592,uuid='36801d74b8454b93a92f39c96308216a';
const sha=b=>crypto.createHash('sha256').update(b).digest('hex');

function checkLayout(mbr,sb){
    assert(mbr.length===sector && mbr.readUInt16LE(510)===0xaa55,'MBR signature');
    for(const [at,active,begin,stop] of [[446,128,p1,p2],[462,0,p2,end]]){
        assert(mbr[at]===active && mbr[at+4]===131 &&
            mbr.readUInt32LE(at+8)*sector===begin && mbr.readUInt32LE(at+12)*sector===stop-begin,'partition layout');
    }
    assert(mbr.subarray(478,510).every(x=>!x),'unexpected partition');
    assert(sb.length===1024 && sb.readUInt16LE(56)===0xef53 && sb.readUInt16LE(58)===1 &&
        sb.readUInt32LE(24)===2 && sb.readUInt32LE(4)*4096===end-p2,'P2 geometry or state');
    assert(sb.toString('hex',104,120)===uuid && ['PAVO','SINO'].some(label=>sb.subarray(120,136).equals(Buffer.from(label.padEnd(16,'\0')))),'P2 identity');
}
function plan({image,manifest,build,mbr,sb,bytes,logical,identity,expected,backup,p2Hash}){
    assert(bytes===capacity && logical===sector && expected && identity===expected,'target identity');
    checkLayout(mbr,sb);
    assert(backup && backup.bytes===end-p2 && backup.sha256===p2Hash && backup.mbr===sha(mbr) &&
        /^[a-f0-9]{64}$/.test(p2Hash),'missing or mismatched backup');
    assert(image.length<=p2 && image.readUInt32LE(404)<=p2-p1,'system exceeds P1');
    verify(image,manifest,'HpWorkspace');
    assert(build.remote && build.serialLog && build.debugLog && build.storagePolicy==='HpWorkspace' &&
        build.bootImageSha256===sha(image) && manifest.sha256===build.bootImageSha256,'build identity');
    const root=image.subarray(p1+1024,p1+2048);
    assert(root.readUInt16LE(56)===0xef53 && root.readUInt32LE(24)===2 &&
        root.readUInt32LE(4)*4096===image.length-p1 && root.toString('hex',104,120)!==uuid &&
        root.subarray(120,131).equals(Buffer.from('PAVO-SYSTEM')),'system identity');
    const kernel=sector+BOOT_LOADER_BYTES,stop=kernel+Math.ceil(manifest.kernelBytes/sector)*sector;
    assert(stop<=p1 && image.length>p1,'boot overlap');
    // Write the entry point last. Never copy the installer partition table.
    return [['system',p1,image.length],['kernel',kernel,stop],['loader',sector,kernel],['bootstrap',0,440]]
        .map(([name,start,end])=>({name,start,end,sha256:sha(image.subarray(start,end))}));
}
module.exports={plan,checkLayout,sha,p1,p2,end,capacity,uuid};
