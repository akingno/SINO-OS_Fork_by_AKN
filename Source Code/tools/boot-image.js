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
        system.toString('ascii',1144,1155)!=='SINO-SYSTEM') throw Error('Invalid system volume');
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
       boot.toString('ascii',params-8,params)!=='SINOHD01' || loader.length!==layout.BOOT_LOADER_BYTES)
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
module.exports={capacity,putSystem,publish};
