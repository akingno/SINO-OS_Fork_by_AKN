'use strict';
const fs=require('node:fs'), path=require('node:path');
const {execFileSync}=require('node:child_process');
const {llvm}=require('./host-tools');
const pe=require('./kernel-pe');

// LLD's COFF driver concatenates .bss after initialized .data. Measure
// that boundary with the actual COMDAT selection, then reserve only virtual
// bytes before the first BSS object. No padding enters the BIOS payload.
function link(stem,nasm,entry) {
    const cwd=path.dirname(stem), name=path.basename(stem);
    const objects=fs.readFileSync(path.join(stem,'sources.txt'),'utf8').trim().split('\n')
        .map(src=>name+'/'+src.replaceAll('/','-')+'.o');
    const start=name+'-start.o', end=name+'-end.o';
    const run=(cmd,args)=>execFileSync(cmd,args,{cwd,windowsHide:true,stdio:'inherit'});
    const markers=path.resolve(__dirname,'../src32/boundaries.asm');
    const assemble=(which,out)=>run(nasm,['-f','win32','-Wall','-Werror','-D'+which,markers,'-o',out]);
    assemble('LAST',end);
    const lld=llvm('ld.lld');
    function pass(padding,output) {
        assemble('PADDING='+padding,start);
        run(lld,['-flavor','link','/machine:x86','/entry:start','/subsystem:native',
            '/nodefaultlib','/fixed','/safeseh:no','/base:0x10000','/timestamp:0',
            '/debug:dwarf','/opt:noref,noicf','/wx','/map:'+name+'.map','/out:'+output,
            entry,start,...objects,end]);
    }
    const probe=name+'-measure.exe';
    pass(0,probe);
    const padding=0x100000-pe.symbols(path.join(cwd,probe)).address('___bss_start');
    if (padding<0 || padding>=0x100000) throw Error('Invalid BSS reservation '+padding);
    pass(padding,name+'.exe');
    fs.unlinkSync(path.join(cwd,probe));
}
if (require.main===module) link(...process.argv.slice(2));
