const fs=require('node:fs'),path=require('node:path'),crypto=require('node:crypto');
const version=require('./tools/product-version');
const root=__dirname,build=path.join(root,'build32'),variant=process.argv[2]||'normal';
const destination=path.resolve(process.argv[4]||build);
const storagePolicy=require('./tools/boot-image').policy(process.argv[7],process.argv[8],process.argv[9]);
const filename=variant==='test'?'PAVONIS-test.img':require('./tools/boot-image').filename(storagePolicy);
const targetImage=path.join(destination,filename);
const boot=fs.readFileSync(path.join(build,'boot.bin')),loader=fs.readFileSync(path.join(build,'loader.bin')),kernel=fs.readFileSync(path.join(build,`kernel-${variant}.bin`));
const kernelLayout=JSON.parse(fs.readFileSync(path.join(build,'kernel-'+variant+'.layout.json')));
const digest=data=>crypto.createHash('sha256').update(data).digest('hex');
if (kernelLayout.variant!==variant || kernelLayout.entry!==0x11000 || kernelLayout.bssStart!==0x100000 ||
    !(kernelLayout.end>=kernelLayout.bssStart && kernelLayout.end<0x1d0000) ||
    kernelLayout.flat!==kernel.length || kernelLayout.sha256!==digest(kernel) ||
    kernelLayout.peSha256!==digest(fs.readFileSync(path.join(build,'kernel-'+variant+'.exe'))))
    throw Error('Kernel layout or identity mismatch');

const bridge = (process.argv[3] || '').toLowerCase() === 'true';
const entries=['README.TXT','ABOUT.TXT','KERNEL.TXT','SOURCES.TXT'].map(name=>[name,fs.readFileSync(path.join(root,'disk32',name))]);
// Keep the checked-in text readable both in the source tree and in a release.
function checkTitle(name,data) {
    const title=data.toString('utf8').split(/\r?\n/,1)[0];
    if(!title.split(' ').includes(version))throw Error(name+' must identify Pavonis OS '+version);
}
for(const [name,data] of entries)checkTitle(name,data);
for(const name of ['Getting Started.txt','Release Notes.md'])
    checkTitle(name,fs.readFileSync(path.join(root,'release',name)));
// Keep the full project copyright and MIT terms with bootable distributions.
entries.push(['LICENSE.TXT',fs.readFileSync(path.join(root,'LICENSE'))]);
const user=path.join(build,'user','all');
const registry=require('./tools/user-programs').programs(bridge);
const action=bridge?'bridge':process.argv[10]?.toLowerCase()==='true'?'remote':'build';
const artifacts=require('./tools/build-xqtb').verifySystem(user,action);
for(const [name] of registry.images) {
    const target=bridge && name==='pvsh'?'pvsh-bridge':name;
    entries.push([name.toUpperCase()+'.XQTB',artifacts.get(target)]);
}
for(const [name] of registry.bundled)
    entries.push([name.toUpperCase()+'.XQTB',artifacts.get(name),'/apps/']);
const manifest=[],systemEntries=[{path:'/apps',directory:true},{path:'/home/user',directory:true}];
if(action!=='build') systemEntries.push({path:'/installed',directory:true});
for(let i=0;i<entries.length;i++){
    let [name,data,dir="/boot/"]=entries[i];if(name.endsWith('.TXT'))data=Buffer.from(data.toString().replace(/\r?\n/g,'\r\n'),'utf8');
    systemEntries.push({path:dir+name.toLowerCase(),data,mode:name.endsWith('.XQTB')?0o755:0o644});
    manifest.push({path:dir+name.toLowerCase(),name,bytes:data.length,sha256:crypto.createHash('sha256').update(data).digest('hex'),payload: data.toString('base64')});
}
if (bridge) {
    const fixtures = path.join(user,'fixtures');
    const put = (name,data)=>{
        const path='/boot/'+name;
        systemEntries.push({path,data,mode:0o755});
        manifest.push({path,name:name.toUpperCase(),bytes:data.length,sha256:crypto.createHash('sha256').update(data).digest('hex'),payload:data.toString('base64')});
    };
    for (const name of fs.readdirSync(fixtures)) put(name,fs.readFileSync(path.join(fixtures,name)));
    const bytes = fs.readFileSync(path.join(fixtures,'elf-independent.xqtb'));
    put('elf-short.xqtb',bytes.subarray(0,51));
    put('elf-other.xqtb',Buffer.alloc(4096));
    // Same basename as the good fixture, with an invalid .symtab sh_link.
    const broken = fs.readFileSync(path.join(fixtures,'elf-crash.xqtb'));
    const table=broken.readUInt32LE(32), count=broken.readUInt16LE(48);
    let found=false;
    for(let i=0;i<count;i++) if(broken.readUInt32LE(table+i*40+4)===2) {
        broken.writeUInt32LE(count,table+i*40+24);
        found=true;
    }
    if(!found) throw Error('Missing fixture symtab');
    put('shadow/elf-crash.xqtb',broken);
}
// Publish the boot image and manifest only after ext2 capacity checks succeed.
// Exact system image and blank ext2 data template accompany each build.
const {generate}=require('./tools/ext2-image');
for(const [name,capacityBytes,files] of [
    [`system-${variant}.ext2`,require('./tools/boot-image').capacity(systemEntries),systemEntries],
    ['empty-data.ext2',16*1024*1024,[{path:'/user',directory:true},{path:'/lost+found',directory:true,mode:0o700,reserveBytes:12*1024}]]]) {
    const target=path.join(build,name),temporary=target+'.new-'+crypto.randomBytes(8).toString('hex');
    try { generate({output:temporary,capacityBytes,entries:files,system:files===systemEntries});fs.renameSync(temporary,target); }
    finally { if(fs.existsSync(temporary))fs.unlinkSync(temporary); }
    console.log(`Built ext2 sidecar ${name}: ${capacityBytes} bytes`);
}

const system=fs.readFileSync(path.join(build,`system-${variant}.ext2`));
const image=require('./tools/boot-image').publish(targetImage,boot,loader,kernel,system);
fs.writeFileSync(path.join(build,`manifest-${variant}.json`),JSON.stringify({remote:process.argv[10]?.toLowerCase()==='true',storagePolicy,imageBytes:image.length,systemUuid:system.subarray(1128,1144).toString('hex'),serialLog:(process.argv[6]||'').toLowerCase()==='true',debugLog:(process.argv[5]||'').toLowerCase()==='true',ext2System:true,name:'PAVONIS',version,bits:32,interface:'PAVONIS CLI / ShellBridge',filename,kernelBytes:kernel.length,bssEnd:kernelLayout.end,sha256:crypto.createHash('sha256').update(image).digest('hex'),files:manifest},null,2)+'\n');
console.log(`Built ${filename}: native 32-bit kernel ${kernel.length} bytes, ext2 system image`);
