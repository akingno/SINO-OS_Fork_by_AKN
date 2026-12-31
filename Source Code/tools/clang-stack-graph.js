'use strict';
const fs = require('node:fs');
const path = require('node:path');
const {execFileSync} = require('node:child_process');
const {createHash} = require('node:crypto');
const {llvm} = require('./host-tools');

function check(ok, message) {
    if (!ok) throw Error(message);
}

// COFF symbol values are section-relative. COMDATs can start at the same
// offset in the same object. Never use a bare offset or demangled name as ID.
function object(file, data, usage) {
    const u16 = p => data.readUInt16LE(p), u32 = p => data.readUInt32LE(p);
    check(u16(0) === 0x14c && !u16(16), file+' expected i386 COFF object');
    const table = u32(8), count = u32(12), strings = table + 18*count;
    function str(p, size) {
        const end = data.indexOf(0,p);
        return data.toString('ascii',p,end < 0 ? p+size : Math.min(end,p+size));
    }
    const long = i => str(strings+i, data.length);
    const sections = new Map(), symbols = new Map(), nodes = [], frames = new Map();
    for (const line of usage.split(/\r?\n/).filter(Boolean)) {
        const match = /^(.+:\d+):([^\t]+)\t(\d+)\tstatic$/.exec(line);
        check(match, file+' dynamic or invalid frame '+line);
        const [,source,name,size] = match;
        check(!frames.has('_'+name), file+' duplicate frame '+name);
        frames.set('_'+name,{source,bytes:Number(size)});
    }
    for (let i=0; i<u16(2); ++i) {
        const p=20+i*40, short=str(p,8);
        const name=short.startsWith('/') ? long(Number(short.slice(1))) : short;
        const size=u32(p+16), start=u32(p+20), code=!!(u32(p+36)&32);
        check(!sections.has(name), file+' ambiguous section '+name);
        sections.set(name,{name,index:i+1,size,code,start,relocs:new Map(),at:new Map(),ins:new Map()});
    }
    const list=[...sections.values()];
    for (let i=0; i<count;) {
        const p=table+18*i, name=u32(p) ? str(p,8) : long(u32(p+4));
        const section=list[u16(p+12)-1], offset=u32(p+8);
        symbols.set(i,{section,name,offset});
        if (section?.code && u16(p+14)===32) {
            const id=file+':'+section.name+'+'+offset.toString(16);
            let node=section.at.get(offset);
            if (!node) {
                node={id,file,section,offset,aliases:[],edges:[],cleanup:0};
                section.at.set(offset,node);
                nodes.push(node);
            }
            node.aliases.push({name,external:data[p+16]===2});
            if (frames.has(name)) {
                const frame=frames.get(name);
                check(!node.name || node.bytes===frame.bytes,id+' inconsistent alias '+name);
                Object.assign(node,frame,{name,raw:name});
                frames.delete(name);
            }
        }
        i+=1+data[p+17];
    }
    check(!frames.size,file+' orphan frames '+[...frames.keys()].join(','));
    for (const s of list) {
        const p=20+(s.index-1)*40;
        for (let j=0; j<u16(p+32); ++j) {
            const r=u32(p+24)+10*j;
            s.relocs.set(u32(r),{symbol:symbols.get(u32(r+4)),type:u16(r+8)});
        }
        if (!s.code || !s.size) continue;
        check(s.at.has(0),file+' missing function at '+s.name);
        const ordered=[...s.at.values()].sort((a,b)=>a.offset-b.offset);
        ordered.forEach((n,i)=>{
            check(n.name,n.id+' missing frame '+n.aliases[0].name);
            n.end=ordered[i+1]?.offset ?? s.size;
        });
    }
    return {file,data,sections,nodes};
}

function decode(objects, listing) {
    let obj, s, index=0;
    for (const line of listing.split(/\r?\n/)) {
        if (line.includes('file format coff-i386')) {
            obj=objects[index++];
            check(obj && line.includes(obj.file+'.o:'),'Unexpected disassembly '+line);
            s=null;
            continue;
        }
        const header=/^Disassembly of section (.+):$/.exec(line);
        if (header) {
            s=obj.sections.get(header[1]);
            check(s?.code,obj.file+' unknown code section '+header[1]);
            continue;
        }
        if (!s || !/^\s*[0-9a-f]+:/.test(line)) continue;
        const m=/^\s*([0-9a-f]+): ((?:[0-9a-f]{2} *)+)\s+(\S+)\s*(.*)$/.exec(line);
        check(m,obj.file+' invalid instruction '+line);
        const pc=parseInt(m[1],16), bytes=Buffer.from(m[2].replaceAll(' ',''),'hex');
        check(bytes.length && bytes.equals(obj.data.subarray(s.start+pc,s.start+pc+bytes.length)),
            obj.file+' instruction bytes mismatch '+line);
        const op=m[3].replace(/^(call|ret|jmp|pushf?|popf?|mov|lea|add|sub|and|cmp|test|xchg)l$/,'$1');
        const arg=m[4].split('#')[0].replace(/\s+/g,'').replace(/^\*\(,/,'*0x0(,');
        s.ins.set(pc,{pc,next:pc+bytes.length,op,arg,obj});
    }
    check(index===objects.length,'Incomplete object disassembly');
    for (const obj of objects) {
        for (const s of obj.sections.values()) {
            if (!s.code) continue;
            for (let pc=0; pc<s.size;) {
                const ins=s.ins.get(pc);
                check(ins,obj.file+' missing disassembly '+s.name+'+'+pc.toString(16));
                pc=ins.next;
            }
        }
        for (const n of obj.nodes) {
            const returns=new Set();
            for (let pc=n.offset; pc<n.end;) {
                const ins=n.section.ins.get(pc);
                check(ins,n.id+' invalid boundary');
                if (ins.op==='ret') returns.add(ins.arg ? Number(ins.arg.slice(1)) : 0);
                pc=ins.next;
            }
            check(returns.size<=1,n.id+' inconsistent return cleanup');
            n.cleanup=[...returns][0] ?? 0;
        }
    }
}

// Clang emits pointer tables in .rdata or after the body of a COMDAT.
// Validate each DIR32 entry against the owning function and instruction map.
function jumpTable(n,ins) {
    const m=/^\*0x([0-9a-f]+)\(,%\w+,4\)$/.exec(ins.arg);
    const reloc=n.section.relocs.get(ins.next-4);
    const table=reloc?.symbol.section;
    check(m && reloc?.type===6 && table,n.id+' unresolved jump at '+ins.pc.toString(16));
    const targets=[], start=parseInt(m[1],16)+reloc.symbol.offset;
    for (let i=start; i<table.size; i+=4) {
        const r=table.relocs.get(i);
        if (r?.type!==6 || r.symbol.section!==n.section) break;
        const pc=ins.obj.data.readUInt32LE(table.start+i)+r.symbol.offset;
        if (pc<n.offset || pc>=n.end) break;
        targets.push(pc);
    }
    check(targets.length,n.id+' empty jump table');
    if (table.code) {
        check(table===n.section && start>=n.offset && start+4*targets.length<=n.end,n.id+' invalid inline table');
        (n.tables ??= []).push({symbol:n.raw,offset:start-n.offset,targets:targets.map(pc=>pc-n.offset)});
    }
    return targets;
}

const assembly = new Map([['_task_switch',16],['_idle_halt',0],['_test_page_fault',0],['_test_invalid_opcode',0]]);
function direct(n,ins,globals) {
    const {section:s}=n;
    const r=s.relocs.get(ins.next-4);
    if (r) {
        const sym=r.symbol;
        check(r.type===20 && ins.obj.data.readInt32LE(s.start+ins.next-4)===0,
            n.id+' unsupported call relocation '+sym.name);
        if (assembly.has(sym.name)) return {name:sym.name,bytes:assembly.get(sym.name),cleanup:0,asm:true};
        const target=sym.section?.at.get(sym.offset) ?? globals.get(sym.name);
        check(target,n.id+' unresolved '+sym.name);
        return target;
    }
    const pc=parseInt(ins.arg,16);
    if (ins.op!=='call' && pc>=n.offset && pc<n.end) return pc;
    const target=s.at.get(pc);
    check(target,n.id+' unresolved local '+ins.arg);
    return target;
}

// Follow machine control flow. .su excludes transient pushes. Charge the
// live ESP delta at each call, not a sum of .su and saved registers.
function trace(n,globals) {
    const seen=new Map(), todo=[[n.offset,0,null]];
    n.peak=n.bytes;
    while (todo.length) {
        let [pc,sp,bp]=todo.pop();
        const ins=n.section.ins.get(pc);
        const where=n.id+' '+n.name+' @'+pc.toString(16);
        check(ins && pc>=n.offset && pc<n.end,where+' falls outside function');
        if (seen.has(pc)) {
            const previous=seen.get(pc);
            check(previous.sp===sp,where+' inconsistent stack '+sp+' vs '+previous.sp);
            // EBP can also be a scratch register. Propagate both states until
            // they merge or the code actually tries to restore ESP from EBP.
            if (previous.bases.has(bp)) continue;
            previous.bases.add(bp);
        } else {
            seen.set(pc,{sp,bases:new Set([bp])});
        }
        const {op,arg,next}=ins;
        if (op==='ret') {
            check(sp===0,where+' unbalanced return '+sp);
            continue;
        }
        if (op==='ud2') continue;
        if (/^(call|j\w+|loop\w*)$/.test(op)) {
            if (op==='jmp' && arg.startsWith('*')) {
                for (const dest of jumpTable(n,ins)) todo.push([dest,sp,bp]);
                continue;
            }
            if (arg.startsWith('*')) check(op==='call',where+' unresolved branch');
            const target=arg.startsWith('*') ? null : direct(n,ins,globals);
            if (typeof target==='number') todo.push([target,sp,bp]);
            else {
                const tail=op!=='call';
                check(!tail || sp===0,where+' unrestored tail jump');
                n.edges.push({target,pc,tail,cost:tail ? 0 : sp+4});
                if (target?.file==='panic' && (target.name.startsWith('finish(') ||
                    (target.name==='panic' && next===n.end))) continue;
                if (!tail) sp-=target?.cleanup ?? 0;
            }
            if (op==='jmp') continue;
        } else if (op==='push' || op==='pushf') sp+=4;
        else if (op==='pop' || op==='popf') {
            check(arg!=='%esp',where+' pop esp');
            if (arg==='%ebp') bp=null;
            sp-=4;
        } else if (op==='mov' && arg==='%esp,%ebp') bp=sp;
        else if (arg.endsWith(',%esp') && !/^(cmp|test)$/.test(op)) {
            const imm=/^\$(-?0x[0-9a-f]+),%esp$/.exec(arg);
            const restore=/^(-?0x[0-9a-f]+)?\(%ebp\),%esp$/.exec(arg);
            if (imm && (op==='add'||op==='sub')) sp+=(op==='add'?-1:1)*(parseInt(imm[1],16)|0);
            else if (imm && op==='and' && (parseInt(imm[1],16)|0)===-8) sp+=4;
            else if (op==='lea' && restore && bp!==null) sp=bp-parseInt(restore[1]||'0',16);
            else if (op==='mov' && arg==='%ebp,%esp' && bp!==null) sp=bp;
            else throw Error(where+' unknown ESP change '+op+' '+arg);
        } else check(!/^(<unknown>|enter|leave|push|pop|iret|lcall|ljmp|ret|\.byte|\(bad)/.test(op) &&
            arg!=='%esp' && !/(^|,)%sp$/.test(arg) && !(op==='xchg' && arg.startsWith('%esp,')),
            where+' unsupported '+op+' '+arg);
        if (arg.endsWith(',%ebp') && arg!=='%esp,%ebp' && !/^(cmp|test)$/.test(op)) bp=null;
        check(Number.isSafeInteger(sp) && sp>=0,where+' invalid depth '+sp);
        n.peak=Math.max(n.peak,sp);
        todo.push([next,sp,bp]);
    }
    for (let pc=n.offset; pc<n.end;) {
        const ins=n.section.ins.get(pc);
        const data=n.tables?.some(t=>pc>=n.offset+t.offset && pc<n.offset+t.offset+t.targets.length*4);
        check(!data || !seen.has(pc),n.id+' execution enters jump table');
        if (!data && (ins.op==='call' || n.section.relocs.get(ins.next-4)?.type===20)) {
            check(seen.has(pc),n.id+' '+n.name+' unvisited call or jump @'+pc.toString(16));
        }
        pc=ins.next;
    }
}

function load(dir,plan) {
    const manifest=JSON.parse(fs.readFileSync(path.join(dir,'manifest.json')));
    function read(file) {
        const data=fs.readFileSync(path.join(dir,file));
        check(createHash('sha256').update(data).digest('hex')===manifest[file],file+' stale or corrupt');
        return data;
    }
    const sources=read('sources.txt').toString().trim().split('\n');
    check(JSON.stringify(sources)===JSON.stringify(plan.sources),'Kernel source list mismatch');
    const flags=read('flags.txt').toString().trim().split('\n');
    check(JSON.stringify(flags.filter(f=>f.startsWith('-D')))===
        JSON.stringify(plan.flags.filter(f=>f.startsWith('-D'))),'Kernel build flags mismatch');
    const objects=sources.map(src=>{
        const file=src.replaceAll('/','-');
        return object(file,read(file+'.o'),manifest[file+'.su'] ? read(file+'.su').toString() : '');
    });
    const nodes=objects.flatMap(o=>o.nodes);
    const options={encoding:'utf8',windowsHide:true,maxBuffer:96*1024*1024,cwd:dir};
    decode(objects,execFileSync(llvm('llvm-objdump'),['-d','-z','--triple=i386','--print-imm-hex','--x86-asm-syntax=att',...objects.map(o=>o.file+'.o')],options));
    const names=execFileSync(llvm('llvm-cxxfilt'),['-n'],{...options,input:nodes.map(n=>n.raw.slice(1)).join('\n')+'\n'}).trim().split(/\r?\n/);
    check(names.length===nodes.length,'Incomplete demangling');
    const globals=new Map();
    nodes.forEach((n,i)=>{
        n.name=names[i].replaceAll('(anonymous namespace)','{anonymous}');
        for (const {name,external} of n.aliases) {
            if (external && !globals.has(name)) globals.set(name,n);
        }
    });
    for (const n of nodes) trace(n,globals);
    return {nodes,flags};
}

module.exports={load,trace,object,decode};
