'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const {run}=require('../../tools/output');
const {audit,roots}=require('../../tools/check-clang-stack');
const {trace,object,decode}=require('../../tools/clang-stack-graph');

function node(name,peak=0,file='sample') {
    return {name,file,id:file+':'+name,peak,bytes:peak,edges:[],cleanup:0};
}
function edge(from,target,cost=4) {
    from.edges.push({target,cost,pc:0});
}
function fixture() {
    const nodes=roots(false).map(([,name])=>node(name));
    const [root]=nodes, irq=node('dispatch_device_irq(');
    nodes.push(irq);
    edge(root,irq);
    return {root,nodes,flags:[]};
}
function chain(extra) {
    const g=fixture();
    let tail=g.root;
    for (const size of [1000,1000,1000,1000,1000]) {
        const next=node('level'+g.nodes.length);
        g.nodes.push(next);
        edge(tail,next,size);
        tail=next;
    }
    // 68 entry + 68 nested + 5000 live at calls + 1008 leaf.
    tail.peak=1008+extra;
    return audit(g).reports[0];
}
function instructions(lines,callee=node('target')) {
    const n=node('caller');
    const section={ins:new Map(),at:new Map([[100,callee]]),relocs:new Map()};
    lines.forEach(([op,arg=''],pc)=>section.ins.set(pc,{op,arg,pc,next:pc+1}));
    Object.assign(n,{offset:0,end:lines.length,section});
    trace(n,new Map());
    return n;
}
function coff(usage) {
    const b=Buffer.alloc(97);
    b.writeUInt16LE(0x14c); b.writeUInt16LE(1,2); b.writeUInt32LE(61,8); b.writeUInt32LE(2,12);
    b.write('.text',20); b.writeUInt32LE(1,36); b.writeUInt32LE(60,40); b.writeUInt32LE(32,56);
    b[60]=0xc3;
    for (const [offset,name] of [[61,'_foo'],[79,'_alias']]) {
        b.write(name,offset); b.writeUInt16LE(1,offset+12); b.writeUInt16LE(32,offset+14); b[offset+16]=2;
    }
    return object('fixture',b,usage);
}
const tests={
    'switch-table'() {
        const n=node('switch'), data=Buffer.alloc(8);
        const section={ins:new Map(),relocs:new Map(),at:new Map()};
        const table={start:0,size:8,relocs:new Map()};
        section.relocs.set(3,{type:6,symbol:{section:table,offset:0}});
        section.ins.set(0,{pc:0,next:7,op:'jmp',arg:'*0x0(,%eax,4)',obj:{data}});
        for (const [index,pc] of [[0,7],[4,8]]) {
            data.writeUInt32LE(pc,index);
            table.relocs.set(index,{type:6,symbol:{section,offset:0}});
        }
        section.ins.set(7,{pc:7,next:8,op:'ret',arg:''});
        section.ins.set(8,{pc:8,next:9,op:'call',arg:'64'});
        section.ins.set(9,{pc:9,next:10,op:'ret',arg:''});
        section.at.set(100,node('second-case'));
        Object.assign(n,{section,offset:0,end:10});
        trace(n,new Map());
        assert.equal(n.edges[0].target.name,'second-case');
    },
    'disp32-target'() {
        const n=node('cross'), target=node('external');
        const section={start:0,ins:new Map(),relocs:new Map()};
        section.relocs.set(1,{type:20,symbol:{name:'_external'}});
        section.ins.set(0,{pc:0,next:5,op:'call',arg:'5',obj:{data:Buffer.alloc(5)}});
        section.ins.set(5,{pc:5,next:6,op:'ret',arg:''});
        Object.assign(n,{section,offset:0,end:6});
        trace(n,new Map([['_external',target]]));
        assert.equal(n.edges[0].target,target);
    },
    'path-at-limit'() { assert.equal(chain(0).remaining,0); },
    'path-over-limit'() { assert.throws(()=>chain(4),/6148 exceeds 6144/); },
    'frame-at-limit'() { const g=fixture(); g.root.peak=1024; assert.equal(audit(g).maxFrame,1024); },
    'frame-over-limit'() { const g=fixture(); g.root.peak=1028; assert.throws(()=>audit(g),/frame 1028/); },
    'missing-frame'() { assert.throws(()=>coff(''),/missing frame/); },
    'dynamic-frame'() { assert.throws(()=>coff('x:1:foo\t4\tdynamic'),/dynamic/); },
    'same-address-alias'() {
        const obj=coff('x:1:foo\t4\tstatic');
        const listing='fixture.o: file format coff-i386\nDisassembly of section .text:\n  0: c3   \tretl';
        decode([obj],listing);
        assert.equal(obj.nodes[0].aliases.length,2);
        assert.equal(obj.nodes[0].section.ins.get(0).op,'ret');
        assert.throws(()=>decode([obj],listing.replace('c3','c2')),/bytes mismatch/);
    },
    'missing-root'() { const g=fixture(); g.nodes.shift(); assert.throws(()=>audit(g),/irq_dispatch/); },
    'variant-root'() { const g=fixture(); g.flags.push('-DPAVONIS_SHELL_BRIDGE=1'); assert.throws(()=>audit(g),/firstReader/); },
    'recursive-cycle'() {
        const g=fixture(); edge(g.root,g.root); assert.throws(()=>audit(g),/Unbounded/);
        const v=fixture(),release=node('vfs::release(vfs::Reference<vfs::detail::Node>&, vfs::ReclaimSink&)',0,'vfs-node');
        const view=node('vfs::installed::{anonymous}::forget_cb(',0,'vfs-installed');
        const ext=node('fs::ext2::forget_cb(',512);
        v.nodes.push(release,view,ext); edge(v.root,release); edge(release,null); edge(view,release);
        assert.equal(audit(v).reports[0].bytes,68+68+4*4+512);
        edge(ext,release);
        assert.throws(()=>audit(v),/Unbounded/);
    },
    'unknown-indirect'() { const g=fixture(); edge(g.root,null); assert.throws(()=>audit(g),/unbudgeted indirect/); },
    'bounded-indirect'() {
        const g=fixture(), caller=node('vfs::read_cached(',0,'vfs-cached_read'), cb=node('fs::ext2::read_cb(',512);
        g.nodes.push(caller,cb); edge(g.root,caller); edge(caller,null);
        assert.equal(audit(g).reports[0].bytes,68+68+4+4+512);
    },
    'same-name'() {
        const g=fixture(), a=node('local',40,'a'), b=node('local',80,'b');
        g.nodes.push(a,b); edge(g.root,a); edge(g.root,b);
        assert.equal(audit(g).reports[0].bytes,68+68+4+80);
    },
    'unresolved-direct'() { assert.throws(()=>instructions([['call','99'],['ret']]),/unresolved local/); },
    'call-and-tail'() {
        const n=instructions([['push','%eax'],['call','64'],['add','$0x4,%esp'],['jmp','64']]);
        assert.deepEqual(n.edges.map(e=>e.cost),[8,0]);
    },
    'callee-cleans'() {
        const callee=node('method'); callee.cleanup=4;
        assert.equal(instructions([['push','%eax'],['call','64'],['ret']],callee).edges[0].cost,8);
    },
    'unbounded-loop'() { assert.throws(()=>instructions([['push','%eax'],['jmp','0']]),/inconsistent stack/); },
    'unknown-stack-change'() { assert.throws(()=>instructions([['sub','%eax,%esp'],['ret']]),/unknown ESP/); }
};
const args=process.argv.slice(2);
const selected=args.filter(a=>a.startsWith('--case=')).map(a=>a.slice(7));
assert(args.every(a=>a==='--list' || a.startsWith('--case=')) && selected.length<=1);
const ids=selected.length ? selected : Object.keys(tests);
assert(ids.every(id=>Object.hasOwn(tests,id)));
if (args.includes('--list')) {
    console.log(ids.join('\n')+'\n'+ids.length+' cases');
} else {
    const file=path.join(run('clang-stack'),'clang-stack-report.json');
    const cases=ids.map(id=>{
        try { tests[id](); return {id,result:'PASS'}; }
        catch (error) { process.exitCode=1; return {id,result:'FAIL',error:error.stack}; }
    });
    fs.writeFileSync(file,JSON.stringify({result:process.exitCode?'FAIL':'PASS',cases},null,2));
    console.log('Report: '+file);
}
