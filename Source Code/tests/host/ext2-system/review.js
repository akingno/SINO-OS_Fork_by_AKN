const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const {runSpecialty}=require('../../support/specialty'),{generate}=require('../../../tools/ext2-image');
const names=['cat-4096','cat-4097','cat-70000','review','cp-change','loader-change'];
runSpecialty({name:'ext2-b-review',cases:names.map(name=>({id:'ext2.b.'+name,name})),volumes(folder){
 const buildDir=path.dirname(folder),manifest=JSON.parse(fs.readFileSync(path.join(buildDir,'boot-manifest.json')));const image=Buffer.from(manifest.files.find(f=>f.name==='ELF-LARGE.XQTB').payload,'base64');
 // Each nNNN record takes 32 bytes in the directory ABI. These ties
 // span two 4096-byte pages, even after filtering the hidden entry.
 const sizes=Array.from({length:180},(_,i)=>({
   path:'/user/sizes/n'+String(i).padStart(3,'0'),data:Buffer.alloc(2)
 }));
 for(const [name,bytes] of [['.hidden',2048],['a',1024],['z',1025],['tiny',1023]])
   sizes.push({path:'/user/sizes/'+name,data:Buffer.alloc(bytes)});
 for(const name of ['a','pipe','z']) sizes.push({path:'/user/broken/'+name,data:Buffer.alloc(1)});
 const file=path.join(folder,'review.img');generate({output:file,capacityBytes:32*1024*1024,entries:[...sizes,{path:'/user/changing.xqtb',data:image,mode:0o755},{path:'/user/change-source',data:Buffer.alloc(2*1024*1024,90)},{path:'/user/changed-target',data:Buffer.from('keep')},{path:'/lost+found',directory:true,reserveBytes:12288},...[4096,4097,70000].map(n=>({path:'/user/cat-'+n,data:Buffer.alloc(n,90)})),{path:'/user/special/sub',directory:true},...['link','pipe','device','line\nbreak','zz-last'].map(n=>({path:'/user/special/'+n,data:Buffer.from('ok')}))]});
 const b=fs.readFileSync(file),block=1024<<b.readUInt32LE(1048),ipg=b.readUInt32LE(1064),stride=b.readUInt16LE(1112),gdt=block===1024?2048:block;
 function inode(n){return b.readUInt32LE(gdt+Math.floor((n-1)/ipg)*32+8)*block+((n-1)%ipg)*stride;}
 function entries(n){const at=inode(n),out=[];for(let off=0;off<b.readUInt32LE(at+4);off+=block){const start=b.readUInt32LE(at+40+4*(off/block))*block;for(let p=start;p<start+block;){const ino=b.readUInt32LE(p),len=b.readUInt16LE(p+4),bytes=b[p+6];assert(len>=8);if(ino)out.push({ino,name:b.subarray(p+8,p+8+bytes).toString()});b[p+7]=0;p+=len;}}return out;}
 function walk(n){for(const e of entries(n)){if(e.name==='.'||e.name==='..')continue;const at=inode(e.ino);if((b.readUInt16LE(at)&0xf000)===0x4000)walk(e.ino);else if(['link','pipe','device'].includes(e.name)){b.writeUInt16LE(({link:0xa000,pipe:0x1000,device:0x2000})[e.name]|0o644,at);}}}walk(2);b.writeUInt32LE(b.readUInt32LE(1120)&~2,1120);fs.writeFileSync(file,b);return [{file,ideIndex:1,readonly:false}];
},async run(api){for(const name of names)await api.check(name,async()=>{assert(api.build.ext2System);const start=api.guestLog().length,pid=await api.launch('brokerqa','ext2-'+name);if(name==='loader-change'){await api.until(()=>api.guestLog().slice(start).includes('EXT2 LOADER CHANGE READY'),'loader mutation ready');const session=new (require('../../../tools/run-channel').RunSession)(api.channel);await session.hello();await assert.rejects(session.start('/home/user/changing.xqtb',[],Buffer.alloc(0),2000),e=>e.guestStatus===-11);}
 await api.until(()=>api.guestLog().slice(start).includes(name==='loader-change'?'EXT2 LOADER CHANGE PASS':'EXT2 CANDIDATE SHELL PASS'),'review '+name,60000);await api.gone(pid);});}});
