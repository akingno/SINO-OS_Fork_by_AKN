'use strict';
const fs=require('node:fs'),layout=require('./boot-layout');
const start=layout.BOOT_SYSTEM_START_SECTOR, params=layout.BOOT_PARAMS+8;
const maxSystem=layout.BOOT_DATA_OFFSET-start*512;
function capacity(entries) {
    // Round payload up by file, with room for inode tables, directories and indirect blocks.
    const blocks=entries.reduce((sum,e)=>sum+Math.ceil((e.data?.length||0)/4096)+1,0);
    const bytes=Math.ceil((blocks+64+Math.ceil(blocks/64))/64)*262144;
    if(bytes>maxSystem) throw Error('System image would cross 1 GiB data boundary');
    return bytes;
}
function putSystem(image,system) {
    if (!system.length || system.length%4096 || system.length>maxSystem ||
        system.length+start*512!==image.length || system.readUInt16LE(1080)!==0xef53 ||
        system.readUInt32LE(1048)!==2 || system.readUInt32LE(1028)*4096!==system.length ||
        system.toString('ascii',1144,1155)!=='PAVO-SYSTEM') throw Error('Invalid system volume');
    image.writeUInt32LE(start,params+8);
    image.writeUInt32LE(system.length,params+12);
    system.copy(image,params+16,1128,1144);
    system.copy(image,440,1128,1132);
    image[446]=0x80;
    image[450]=0x83;
    image.set([0x20,0x21,0],447);
    image.set([0xfe,0xff,0xff],451);
    image.writeUInt32LE(start,454);
    image.writeUInt32LE(system.length/512,458);
    system.copy(image,start*512);
}
function publish(target,boot,loader,kernel,system) {
    fs.rmSync(target,{force:true});
    if(boot.length!==512 || boot.readUInt16LE(510)!==0xaa55 ||
       boot.toString('ascii',params-8,params)!=='PAVOHD01' || loader.length!==layout.BOOT_LOADER_BYTES)
        throw Error('Invalid boot stage');
    if(!kernel.length || kernel.length>layout.BOOT_KERNEL_LIMIT ||
       0x11000+Math.ceil(kernel.length/512)*512>0x70000) throw Error('Kernel exceeds 380 KiB');
    const image=Buffer.alloc(start*512+system.length);
    boot.copy(image);
    loader.copy(image,512);
    kernel.copy(image,512+loader.length);
    image.writeUInt32LE(1+loader.length/512,params);
    image.writeUInt32LE(kernel.length,params+4);
    putSystem(image,system);
    const temp=target+'.tmp-'+process.pid;
    try {
        fs.writeFileSync(temp,image,{flag:'wx'});
        fs.renameSync(temp,target);
    } finally { fs.rmSync(temp,{force:true}); }
    return image;
}
function filename(mode) { return mode==='HpWorkspace'?'PAVONIS-hp.img':mode==='ProbeReadOnly'?'PAVONIS-probe.img':mode==='RamOnly'?'PAVONIS-ram.img':'PAVONIS.img'; }
function policy(flag='false',probe='false',hp='false') {
    if(/^true$/i.test(hp) && /^false$/i.test(flag) && /^false$/i.test(probe)) return 'HpWorkspace';
    if(!/^false$/i.test(hp)) throw Error('Invalid HP flag');
    if(/^true$/i.test(probe) && /^false$/i.test(flag)) return 'ProbeReadOnly';
    if(!/^false$/i.test(probe)) throw Error('Invalid probe flag');
    if(!/^(true|false)$/i.test(flag)) throw Error('Invalid storage policy flag');
    return flag.toLowerCase()==='true'?'RamOnly':'Auto';
}
function verify(image,manifest,expected,legacy=false) {
    const brand=legacy?'SINO':'PAVONIS';
    const ram=expected==='RamOnly'||expected==='ProbeReadOnly'||expected==='HpWorkspace';
    if((!ram && expected!=='Auto') || manifest.storagePolicy!==expected ||
       manifest.filename!==filename(expected).replace(/^PAVONIS/,brand) ||
       image.length!==manifest.imageBytes || image.length<=start*512 || image.length%512 ||
       image.readUInt16LE(510)!==0xaa55 || image.toString('ascii',params-8,params)!==(legacy?'SINOHD01':'PAVOHD01') ||
       image.readUInt32LE(params)!==1+layout.BOOT_LOADER_BYTES/512 ||
       image.readUInt32LE(params+4)!==manifest.kernelBytes || !manifest.kernelBytes ||
       manifest.kernelBytes>layout.BOOT_KERNEL_LIMIT ||
       image.readUInt32LE(params+8)!==start || image.readUInt32LE(454)!==start ||
       image.readUInt32LE(params+12)!==image.length-start*512 ||
       image.readUInt32LE(458)*512!==image.length-start*512 ||
       image.toString('hex',params+16,params+32)!==manifest.systemUuid ||
       image.toString('hex',start*512+1128,start*512+1144)!==manifest.systemUuid ||
       image.toString('ascii',512+layout.BOOT_LOADER_BYTES-4,512+layout.BOOT_LOADER_BYTES)!==(ram?'RAM1':'AUT1') ||
       !image.subarray(512+layout.BOOT_LOADER_BYTES,start*512).includes(brand+' storage='+expected+'\n'))
        throw Error('Boot layout or storage policy mismatch');
}
module.exports={capacity,putSystem,publish,policy,verify,filename};
