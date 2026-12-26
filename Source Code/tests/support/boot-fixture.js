// Rewrite a private candidate system volume from the exact build manifest.
const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
module.exports=function(iso,buildDir,directory,replacements,hello){
 const layout=require('../../tools/boot-layout'),manifest=JSON.parse(fs.readFileSync(path.join(buildDir,'boot-manifest.json')));
 const entries=[{path:'/home/user',directory:true},...manifest.files.map(f=>({path:'/boot/'+f.name.toLowerCase(),data:replacements[f.name]||Buffer.from(f.payload,'base64'),mode:f.name.endsWith('.SNX')?0o755:0o644}))];
 for(const name of Object.keys(replacements))assert(manifest.files.some(f=>f.name===name));
 if(hello) {
   assert(!entries.some(e=>e.path==='/boot/hello.snx'));
   entries.push({path:'/boot/hello.snx',data:hello,mode:0o755});
 }
 const output=path.join(directory,'fixture-system.ext2');require('../../tools/ext2-image').generate({output,capacityBytes:layout.BOOT_SYSTEM_SECTORS*512,entries});
 const boot=iso.readUInt32LE(iso.readUInt32LE(17*2048+71)*2048+40)*2048;
 fs.readFileSync(output).copy(iso,boot+layout.BOOT_SYSTEM_START_SECTOR*512);
};
