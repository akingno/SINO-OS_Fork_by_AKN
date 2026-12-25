const fs=require('node:fs'),crypto=require('node:crypto');
// Bounded memory even for multi-GiB private VM images.
module.exports=function hashFile(file){const fd=fs.openSync(file,'r'),buffer=Buffer.alloc(1024*1024),hash=crypto.createHash('sha256');try{let count;while((count=fs.readSync(fd,buffer,0,buffer.length,null))!==0)hash.update(buffer.subarray(0,count));return hash.digest('hex');}finally{fs.closeSync(fd);}};
