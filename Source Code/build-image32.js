const fs=require('node:fs'),path=require('node:path'),crypto=require('node:crypto');
const root=__dirname,build=path.join(root,'build32'),variant=process.argv[2]||'normal';
const layout=require('./tools/boot-layout');
const sectors=layout.BOOT_SECTORS,clusterBytes=layout.BOOT_CLUSTER_SECTORS*512;
const image=Buffer.alloc(sectors*512),reserved=layout.BOOT_RESERVED_SECTORS,rootSector=reserved+2*layout.BOOT_FAT_SECTORS,dataSector=rootSector+layout.BOOT_ROOT_ENTRIES/16;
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
const fat=Buffer.alloc(layout.BOOT_FAT_SECTORS*512);fat.set([0xf0,0xff,0xff]);
function setFat(c,v){const n=c+(c>>1);if(c&1){fat[n]=(fat[n]&15)|((v&15)<<4);fat[n+1]=v>>4;}else{fat[n]=v&255;fat[n+1]=(fat[n+1]&240)|(v>>8);}}
const bridge = (process.argv[3] || '').toLowerCase() === 'true';
const entries=['README.TXT','ABOUT.TXT','KERNEL.TXT','SOURCES.TXT'].map(name=>[name,fs.readFileSync(path.join(root,'disk32',name))]);entries.push(['MBR.BIN',fs.readFileSync(path.join(build,'mbr.bin'))]);
if (bridge || variant === 'test') {
    entries.push(['DEMO.SH', fs.readFileSync(path.join(root, 'disk32', 'DEMO.SH'))]);
    entries.push(['HELLO.F32', fs.readFileSync(path.join(build, 'hello.bin'))]);
}
// Keep the full project copyright and MIT terms with bootable distributions.
entries.push(['LICENSE.TXT',fs.readFileSync(path.join(root,'LICENSE'))]);
for(const name of (process.env.SINO_EXT2_CANDIDATE==='1'?['conhost','gsh','gcmd']:['conhost','writer','tview','gsh','gcmd']))entries.push([name.toUpperCase()+'.SNX',fs.readFileSync(path.join(build,'user',name+'.snx'))]);
if(bridge)for(const name of ['ext2qa','termtest','pipetest','fstest','clitest','comptest','poltest','probe','fault','iofault','spin','udfault','nettest','brokerqa','heaptest','memv2','reclaim'])entries.push([name.toUpperCase()+'.SNX',fs.readFileSync(path.join(build,'user',name+'.snx'))]);
const directory=Buffer.alloc(layout.BOOT_ROOT_ENTRIES*32);directory.write('SINO       ',0,'ascii');directory[11]=8;
let next=2;const manifest=[],systemEntries=[{path:'/home/user',directory:true}];
for(let i=0;i<entries.length;i++){
    let [name,data]=entries[i];if(name.endsWith('.TXT'))data=Buffer.from(data.toString().replace(/\r?\n/g,'\r\n'),'utf8');
    systemEntries.push({path:'/boot/'+name.toLowerCase(),data,mode:name.endsWith('.SNX')?0o755:0o644});
    const count=Math.ceil(data.length/clusterBytes),clusters=Array.from({length:count},(_,j)=>next+j*(i===0?2:1));next=clusters.at(-1)+1;
    const e=(i+1)*32,[base,ext]=name.split('.');directory.write(base.padEnd(8)+ext.padEnd(3),e,'ascii');directory[e+11]=32;
    directory.writeUInt16LE(clusters[0]||0,e+26);directory.writeUInt32LE(data.length,e+28);directory.writeUInt16LE(((2026-1980)<<9)|(10<<5)|18,e+24);
    clusters.forEach((c,j)=>{if(dataSector+(c-2)*layout.BOOT_CLUSTER_SECTORS+layout.BOOT_CLUSTER_SECTORS>sectors)throw Error('Floppy full');setFat(c,clusters[j+1]||0xfff);data.copy(image,(dataSector+(c-2)*layout.BOOT_CLUSTER_SECTORS)*512,j*clusterBytes,(j+1)*clusterBytes);});
    manifest.push({name,bytes:data.length,clusters,sha256:crypto.createHash('sha256').update(data).digest('hex'),payload: data.toString('base64')});
}
fat.copy(image,reserved*512);fat.copy(image,(reserved+layout.BOOT_FAT_SECTORS)*512);directory.copy(image,rootSector*512);
const filename=variant==='test'?'sino32-test.img':'sino.img';fs.writeFileSync(path.join(root,filename),image);
fs.writeFileSync(path.join(build,`manifest-${variant}.json`),JSON.stringify({name:'SINO',version:'0.10',bits:32,interface:'SINO CLI / ShellBridge',filename,kernelBytes:kernel.length,bssEnd:parseInt(bss[1],16),sha256:crypto.createHash('sha256').update(image).digest('hex'),files:manifest},null,2)+'\n');
console.log(`Built ${filename}: native 32-bit kernel ${kernel.length} bytes, FAT12 + full RAM disk`);
// B0 produces reviewable sidecars. Boot payload remains FAT12 until B/C.
const {generate}=require('./tools/ext2-image');
for(const [name,capacityBytes,files] of [
    [`system-${variant}.ext2`,layout.BOOT_SYSTEM_SECTORS*512,systemEntries],
    ['empty-data.ext2',16*1024*1024,[{path:'/user',directory:true},{path:'/lost+found',directory:true,mode:0o700,reserveBytes:12*1024}]]]) {
    const target=path.join(build,name),temporary=target+'.new-'+crypto.randomBytes(8).toString('hex');
    try { generate({output:temporary,capacityBytes,entries:files});fs.renameSync(temporary,target); }
    finally { if(fs.existsSync(temporary))fs.unlinkSync(temporary); }
    console.log(`Built ext2 sidecar ${name}: ${capacityBytes} bytes`);
}

if(process.env.SINO_EXT2_CANDIDATE==='1') {
    fs.readFileSync(path.join(build,`system-${variant}.ext2`)).copy(image,layout.BOOT_SYSTEM_START_SECTOR*512);
    fs.writeFileSync(path.join(root,filename),image);
    const manifestFile=path.join(build,`manifest-${variant}.json`),candidate=JSON.parse(fs.readFileSync(manifestFile));
    candidate.ext2Candidate=true;candidate.sha256=crypto.createHash('sha256').update(image).digest('hex');
    fs.writeFileSync(manifestFile,JSON.stringify(candidate,null,2)+'\n');
    console.log('Candidate ext2 system region installed');
}
