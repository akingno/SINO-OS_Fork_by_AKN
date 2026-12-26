// Rewrite a private candidate system volume from the exact build manifest.
const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
module.exports=function(bootDisk,buildDir,directory,replacements,hello,apps={}){
 const layout=require('../../tools/boot-layout'),manifest=JSON.parse(fs.readFileSync(path.join(buildDir,'boot-manifest.json')));
 const entries=[{path:'/apps',directory:true},{path:'/home/user',directory:true},...manifest.files.map(f=>({path:'/boot/'+f.name.toLowerCase(),data:replacements[f.name]||Buffer.from(f.payload,'base64'),mode:f.name.endsWith('.SNX')?0o755:0o644}))];
 for(const name of Object.keys(replacements))assert(manifest.files.some(f=>f.name===name));
 if(hello) {
   assert(!entries.some(e=>e.path==='/boot/hello.snx'));
   entries.push({path:'/boot/hello.snx',data:hello,mode:0o755});
 }
 for(const [name,data] of Object.entries(apps)) entries.push({path:'/apps/'+name,data,mode:0o755});
 const output=path.join(directory,'fixture-system.ext2');
 const builder=require('../../tools/boot-image');
 require('../../tools/ext2-image').generate({output,capacityBytes:builder.capacity(entries),system:true,entries});
 const system=fs.readFileSync(output),start=layout.BOOT_SYSTEM_START_SECTOR*512;
 const disk=Buffer.alloc(start+system.length);
 bootDisk.copy(disk,0,0,start);
 builder.putSystem(disk,system);
 return disk;
};
