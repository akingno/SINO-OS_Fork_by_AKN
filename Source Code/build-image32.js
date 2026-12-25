const fs=require('node:fs'),path=require('node:path'),crypto=require('node:crypto');
const root=__dirname,build=path.join(root,'build32'),variant=process.argv[2]||'normal';
const layout=require('./tools/boot-layout');
const sectors=layout.BOOT_SECTORS;
const image=Buffer.alloc(sectors*512),reserved=layout.BOOT_RESERVED_SECTORS;
const boot=fs.readFileSync(path.join(build,'boot.bin')),loader=fs.readFileSync(path.join(build,'loader.bin')),kernel=fs.readFileSync(path.join(build,`kernel-${variant}.bin`));
const kernelOffset=512+loader.length,kernelCapacity=reserved*512-kernelOffset;
// The first stage loads sectors 1..reserved-1 at 0x10000; the second stage
// uses 0x70000 as its bounce buffer. Never let the reserved payload overlap it.
if(boot.length!==512||boot.readUInt16LE(510)!==0xaa55||loader.length!==4096||
   !Number.isSafeInteger(reserved)||reserved<=9||0x10000+(reserved-1)*512>0x70000)
    throw Error('Boot / loader / reserved load range validation failed');
if(kernel.length>kernelCapacity)throw Error(`Kernel ${kernel.length} bytes exceeds reserved capacity ${kernelCapacity}`);
const map=fs.readFileSync(path.join(build,`kernel-${variant}.map`),'utf8');
const bss=map.match(/0x([0-9a-f]+)\s+___bss_end/);if(!bss||parseInt(bss[1],16)<0x100000||parseInt(bss[1],16)>=0x1d0000)throw Error('Kernel BSS must stay below the page-table reserve at 0x1e0000');
boot.copy(image);loader.copy(image,512);kernel.copy(image,512+4096);
const bridge = (process.argv[3] || '').toLowerCase() === 'true';
const entries=['README.TXT','ABOUT.TXT','KERNEL.TXT','SOURCES.TXT'].map(name=>[name,fs.readFileSync(path.join(root,'disk32',name))]);
// Keep the full project copyright and MIT terms with bootable distributions.
entries.push(['LICENSE.TXT',fs.readFileSync(path.join(root,'LICENSE'))]);
for(const name of ['conhost','gsh','gcmd'])entries.push([name.toUpperCase()+'.SNX',fs.readFileSync(path.join(build,'user',name+'.snx'))]);
if(bridge)for(const name of ['termtest','pipetest','fstest','clitest','comptest','poltest','probe','fault','iofault','spin','udfault','nettest','brokerqa','heaptest','memv2','reclaim'])entries.push([name.toUpperCase()+'.SNX',fs.readFileSync(path.join(build,'user',name+'.snx'))]);
const manifest=[],systemEntries=[{path:'/home/user',directory:true}];
for(let i=0;i<entries.length;i++){
    let [name,data]=entries[i];if(name.endsWith('.TXT'))data=Buffer.from(data.toString().replace(/\r?\n/g,'\r\n'),'utf8');
    systemEntries.push({path:'/boot/'+name.toLowerCase(),data,mode:name.endsWith('.SNX')?0o755:0o644});
    manifest.push({name,bytes:data.length,sha256:crypto.createHash('sha256').update(data).digest('hex'),payload: data.toString('base64')});
}
const filename=variant==='test'?'sino32-test.img':'sino.img';fs.writeFileSync(path.join(root,filename),image);
fs.writeFileSync(path.join(build,`manifest-${variant}.json`),JSON.stringify({name:'SINO',version:'0.10',bits:32,interface:'SINO CLI / ShellBridge',filename,kernelBytes:kernel.length,bssEnd:parseInt(bss[1],16),sha256:crypto.createHash('sha256').update(image).digest('hex'),files:manifest},null,2)+'\n');
console.log(`Built ${filename}: native 32-bit kernel ${kernel.length} bytes, ext2 system image`);
// Exact system image and blank ext2 data template accompany each build.
const {generate}=require('./tools/ext2-image');
for(const [name,capacityBytes,files] of [
    [`system-${variant}.ext2`,layout.BOOT_SYSTEM_SECTORS*512,systemEntries],
    ['empty-data.ext2',16*1024*1024,[{path:'/user',directory:true},{path:'/lost+found',directory:true,mode:0o700,reserveBytes:12*1024}]]]) {
    const target=path.join(build,name),temporary=target+'.new-'+crypto.randomBytes(8).toString('hex');
    try { generate({output:temporary,capacityBytes,entries:files});fs.renameSync(temporary,target); }
    finally { if(fs.existsSync(temporary))fs.unlinkSync(temporary); }
    console.log(`Built ext2 sidecar ${name}: ${capacityBytes} bytes`);
}

{
    fs.readFileSync(path.join(build,`system-${variant}.ext2`)).copy(image,layout.BOOT_SYSTEM_START_SECTOR*512);
    fs.writeFileSync(path.join(root,filename),image);
    const manifestFile=path.join(build,`manifest-${variant}.json`),candidate=JSON.parse(fs.readFileSync(manifestFile));
    candidate.ext2System=true;candidate.sha256=crypto.createHash('sha256').update(image).digest('hex');
    fs.writeFileSync(manifestFile,JSON.stringify(candidate,null,2)+'\n');
    console.log('Ext2 system region installed');
}
