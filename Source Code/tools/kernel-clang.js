'use strict';
const fs = require('node:fs');
const path = require('node:path');
const {execFileSync} = require('node:child_process');
const {createHash} = require('node:crypto');

function compile({sources, flags, destination}) {
    const out = path.resolve(destination);
    fs.mkdirSync(path.dirname(out), {recursive:true});
    if (fs.existsSync(out)) throw Error('Expected a fresh kernel object directory');
    const names = new Set();
    for (const source of sources) {
        if (!/^[a-z0-9_]+(?:\/[a-z0-9_]+)*$/.test(source) || names.has(source))
            throw Error('Invalid or duplicate kernel source: '+source);
        names.add(source);
    }
    if (!names.size) throw Error('Empty kernel source list');
    const temp = fs.mkdtempSync(out+'.work-');
    const input = path.join(temp,'input'), result = path.join(temp,'result');
    try {
        fs.mkdirSync(input);
        fs.mkdirSync(result);
        fs.cpSync(path.resolve(__dirname,'../src32'),path.join(input,'src32'),{recursive:true});
        const args = ['--target=i386-w64-windows-gnu','-nostdinc','-mstack-alignment=4',
            '-fdebug-compilation-dir=.','-fstack-usage','-Wframe-larger-than=1024'];
        for (let i=0; i<flags.length; ++i) {
            const f = flags[i];
            if (f==='-include') {
                const header = flags[++i], name = path.basename(header);
                if (!['ext2-config.h','build-id.h'].includes(name)) throw Error('Unexpected generated header');
                fs.copyFileSync(header,path.join(input,name),fs.constants.COPYFILE_EXCL);
                args.push(f,name);
            } else {
                if (/[\r\n\0]/.test(f)) throw Error('Invalid kernel flag');
                args.push(f);
            }
        }
        fs.writeFileSync(path.join(input,'flags.txt'),args.join('\n')+'\n');
        fs.writeFileSync(path.join(input,'sources.txt'),sources.join('\n')+'\n');
        const options = {maxBuffer:128*1024*1024,stdio:['pipe','pipe','inherit'],windowsHide:true};
        const archive = execFileSync('tar',['-C',input,'-cf','-','.'],options);
        const script = fs.readFileSync(path.join(__dirname,'kernel-clang.sh'),'utf8').replaceAll('\r','');
        const win = process.platform==='win32';
        const bytes = execFileSync(win?'wsl.exe':'bash',win?['-d','Debian','--exec','bash','-c',script]:['-c',script],
            {...options,input:archive});
        execFileSync('tar',['-C',result,'-xf','-'],{...options,input:bytes});
        const hashes = {};
        for (const name of fs.readdirSync(result).sort()) {
            const data = fs.readFileSync(path.join(result,name));
            hashes[name] = createHash('sha256').update(data).digest('hex');
        }
        fs.writeFileSync(path.join(result,'manifest.json'),JSON.stringify(hashes,null,2)+'\n');
        fs.renameSync(result,out);
    } finally {
        fs.rmSync(temp,{recursive:true,force:true});
    }
}
module.exports = {compile};

function inspect(stem) {
    const {llvm} = require('./host-tools');
    const {BOOT_KERNEL_LIMIT} = require('./boot-layout');
    const exe = stem+'.exe';
    const invoke = (name,...args)=>execFileSync(llvm(name),args,
        {encoding:'utf8',windowsHide:true,maxBuffer:64*1024*1024});
    const layout = invoke('llvm-objdump','-ph',exe);
    const {listing:symbols,address}=require('./kernel-pe').symbols(exe);
    const code = invoke('llvm-objdump','-d','-z','--triple=i386','--x86-asm-syntax=att','--no-show-raw-insn',exe);
    fs.writeFileSync(stem+'.sections',layout);
    fs.writeFileSync(stem+'.nm',symbols);
    fs.writeFileSync(stem+'.asm',code);
    const entry=address('_start'), bssStart=address('___bss_start'), end=address('___bss_end');
    const {flat,sections}=require('./kernel-pe').image(exe);
    fs.writeFileSync(stem+'.bin',flat);
    const text=sections.get('.text'), data=sections.get('.data'), textEnd=address('___text_end');
    if (sections.size!==3 || textEnd!==text.start+text.size || end!==data.start+data.size ||
        data.start+data.raw>bssStart || address('_kmain')<entry || address('_kmain')>=textEnd ||
        entry!==0x11000 || flat[0]!==0xfa || bssStart!==0x100000 || end<bssStart ||
        end>=0x1d0000 || flat.length>BOOT_KERNEL_LIMIT) throw Error('Unexpected kernel layout');
    // A COFF COMDAT may contain a switch table. Only exclude data whose
    // complete relocation list matches the actual linked function addresses.
    const tables=JSON.parse(fs.readFileSync(stem+'.stack.json')).inlineTables;
    const ranges=tables.map(({symbol,offset,targets})=>{
        const base=address(symbol), start=base+offset;
        targets.forEach((target,i)=>{
            if (flat.readUInt32LE(start-entry+i*4)!==base+target) throw Error('Linked jump table mismatch '+symbol);
        });
        return [start,start+4*targets.length];
    });
    const fp=[];
    let owner;
    for (const line of code.split('\n')) {
        const label=/^[0-9a-f]+ <(.+)>:/.exec(line);
        if (label) owner=label[1];
        if (!/^\s*[0-9a-f]+:\s+f\w+|%[xyz]?mm\d/.test(line)) continue;
        const pc=parseInt(line,16);
        if (ranges.some(([start,end])=>pc>=start && pc<end)) continue;
        if (owner!=='__ZN4task4stepEv' || !/\s(fninit|frstor|fnsave)\b/.test(line))
            throw Error('Review FP instruction in '+owner+': '+line);
        fp.push(line);
    }
    for (const op of ['fninit','fnsave','frstor']) {
        if (!fp.some(line=>line.includes(op))) throw Error('Missing scheduler '+op);
    }
    const result={variant:path.basename(stem).slice(7),textEnd,sections:Object.fromEntries(sections),
        peSha256:createHash("sha256").update(fs.readFileSync(exe)).digest("hex"),entry,kmain:address('_kmain'),bssStart,end,flat:flat.length,
        imageFree:BOOT_KERNEL_LIMIT-flat.length,bssFree:0x1d0000-end,fp,
        sha256:createHash('sha256').update(flat).digest('hex')};
    fs.writeFileSync(stem+'.layout.json',JSON.stringify(result,null,2)+'\n');
    console.log(path.basename(stem),result.flat,'bytes, BSS headroom',result.bssFree);
}

if (require.main===module) {
    const [plan,destination] = process.argv.slice(2);
    if (plan==='--inspect') inspect(destination);
    else compile({...JSON.parse(fs.readFileSync(plan,'utf8').replace(/^\uFEFF/,'')),destination});
}
