'use strict';
const fs=require('node:fs');
const {BOOT_KERNEL_LIMIT}=require('./boot-layout');

// COFF objcopy does not flatten PE images. Copy file-backed bytes at their
// load addresses, excluding file alignment padding, debug sections and BSS.
function image(file) {
    const bytes=fs.readFileSync(file);
    const u16=i=>bytes.readUInt16LE(i), u32=i=>bytes.readUInt32LE(i);
    const pe=u32(60), opt=pe+24, base=u32(opt+28), entry=base+u32(opt+16);
    if (u16(0)!==0x5a4d || u32(pe)!==0x4550 || u16(pe+4)!==0x14c ||
        u16(opt)!==0x10b || base!==0x10000 || entry!==0x11000 ||
        u32(opt+32)!==4096 || u32(opt+36)!==512 || u32(pe+8)!==0 || !(u16(pe+22)&1) ||
        u32(opt+104) || u32(opt+136))
        throw Error('Expected fixed i386 PE32 kernel');
    const sections=new Map(), flat=Buffer.alloc(BOOT_KERNEL_LIMIT);
    let length=0;
    for (let i=0;i<u16(pe+6);i++) {
        const p=opt+u16(pe+20)+40*i;
        const name=bytes.toString('ascii',p,p+8).split('\0')[0];
        const start=base+u32(p+12), size=u32(p+8), raw=u32(p+16), offset=u32(p+20);
        const flags=u32(p+36);
        if (flags&0x02000000) continue; // discardable DWARF
        if (!['.text','.rdata','.data','.bss'].includes(name) || sections.has(name))
            throw Error('Unexpected kernel section '+name);
        sections.set(name,{start,size,raw,flags});
        if (name==='.bss' && !raw) continue;
        const at=start-entry, count=Math.min(size,raw);
        if (!count || at<length || at+count>flat.length || !offset || offset+raw>bytes.length ||
            (name!=='.data' && size>raw) || !!(flags&0x20000000)!==(name==='.text'))
            throw Error('Invalid file-backed section '+name);
        bytes.copy(flat,at,offset,offset+count);
        length=at+count;
    }
    if (sections.get('.text')?.start!==entry || flat[0]!==0xfa || !sections.has('.rdata') || !sections.has('.data'))
        throw Error('Incomplete kernel sections or wrong entry instruction');
    return {flat:flat.subarray(0,length),sections,entry};
}
function extract(file,out) {
    fs.writeFileSync(out,image(file).flat);
}

function symbols(file) {
    const listing=require('node:child_process').execFileSync(require('./host-tools').llvm('llvm-nm'),
        ['--defined-only','-n',file],{encoding:'utf8',windowsHide:true,maxBuffer:16*1024*1024});
    const map=new Map();
    for (const row of listing.trimEnd().split(/\r?\n/)) {
        const m=/^([\da-f]{8}) [a-zA-Z?] (.+)$/.exec(row);
        if (!m) throw Error('Invalid llvm-nm row: '+row);
        map.set(m[2],map.has(m[2]) ? null : parseInt(m[1],16));
    }
    function address(name) {
        const value=map.get(name);
        if (value==null) throw Error('Missing or ambiguous kernel symbol '+name);
        return value;
    }
    address('_start');
    return {listing,address,names:map.keys()};
}
module.exports={image,extract,symbols};
