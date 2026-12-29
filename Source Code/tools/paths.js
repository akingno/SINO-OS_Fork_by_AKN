const fs=require('node:fs'),path=require('node:path');
const root=path.resolve(__dirname,'..'),parent=path.dirname(root),publicRuntime=path.join(parent,'Compiled Runtime');
const runtime=fs.existsSync(publicRuntime)?publicRuntime:parent;
module.exports={runtime,bootDisk:process.env.PAVONIS_IMAGE||path.join(runtime,'PAVONIS.img')};
