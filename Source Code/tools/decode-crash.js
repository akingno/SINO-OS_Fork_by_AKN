const fs=require('node:fs'),path=require('node:path');
const {execFileSync}=require('node:child_process');
const {llvm}=require('./host-tools');

function decode(directory,log) {
    const reports=[];
    const pattern=/^USER crash pid=(0x[\da-f]+) tid=(0x[\da-f]+) program=([a-z][a-z0-9_-]*)\.xqtb kind=([^\r\n]+)\r?\n eax=[^\r\n]+\r?\n trace:((?: 0x[\da-f]{8}){1,16})\r?$/gmi;
    for (const [,pid,tid,name,reason,frames] of log.matchAll(pattern)) {
        const file=path.join(directory,'user-symbols',name+'.debug');
        const pcs=frames.trim().split(' ');
        const lines=[name+'.xqtb pid='+pid+' tid='+tid+' '+reason];
        if (fs.existsSync(file)) {
            // A saved return address points just past the call.
            const addresses=pcs.map((pc,i)=>'0x'+(Number(pc)-(i?1:0)).toString(16));
            const locations=execFileSync(llvm('llvm-addr2line'),['-f','-C','-e',file,...addresses],
                {encoding:'utf8',windowsHide:true}).trimEnd().split(/\r?\n/);
            if (locations.length!==2*addresses.length) throw Error("Incomplete llvm-addr2line response");
            pcs.forEach((pc,i)=>lines.push(pc+' '+locations[i*2]+' '+locations[i*2+1]));
        } else lines.push('No symbols: '+frames);
        reports.push(lines.join('\n'));
    }
    return reports.join('\n');
}
module.exports={decode};
if(require.main===module) {
    const [directory,file]=process.argv.slice(2);
    if(!directory||!file) throw Error('Usage: node tools/decode-crash.js <build directory> <kernel.log>');
    console.log(decode(directory,fs.readFileSync(file,'utf8')));
}
