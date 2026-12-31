'use strict';
const fs=require('node:fs');
const {load}=require('./clang-stack-graph');
const Limit=6144, MaxFrame=1024;

function roots(bridge) {
    const contexts=[
        // entry.asm keeps the 60-byte frame, C argument and return address.
        ['Ring 3 interrupt','irq_dispatch',68],
        ['thread first entry','task_first_entry',64],
        ['interrupt switch','task_irq_tail',64],
        ['VFS executor','vfs::execute_request(',0],
        ['kernel init thread','init_thread()',32],
        ['mutex waiter','mutex_waiter()',32],
        ['VFS reclaim worker','vfs::{anonymous}::reclaim_thread()',32],
        ['kernel trampoline','task::{anonymous}::kernelEntry()',60]
    ];
    if (bridge) contexts.push(
        ['cache reader probe','vfs::{anonymous}::firstReader()',32],
        ['ShellBridge command thread','command_thread()',32],
        ['ShellBridge launch worker','run_bridge_launch_thread()',32]);
    return contexts;
}

// These are contracts for the function pointers in the kernel. Keep the
// historical minimum budgets even when all observed callbacks are smaller.
function callbacks(n,nodes,ram,threads) {
    const name=n.name.split('(')[0];
    function family(pattern,floor=0,min=1) {
        const targets=nodes.filter(t=>pattern.test(t.name));
        if (targets.length<min) throw Error(n.id+' '+name+' missing callbacks '+pattern);
        return {targets,floor};
    }
    if (name==='task::{anonymous}::kernelEntry') return {targets:threads,floor:0};
    if (name==='{anonymous}::completeOwner') return family(/^task::resumeObjectCleanup\(/);
    if (name==='mm::range_step') return family(/^task::executeRangeBatch\(.*::__invoke\(/,256,2);
    if (n.file==='fs-block_device' && /^fs::block::(Volume::(read|write|flush)|\{anonymous\}::partial)$/.test(name)) {
        return family(ram ? /MemoryDevice::read_sector\(/ : /MemoryDevice::read_sector\(|::ata_(read|write|flush)\(/,0,ram?1:4);
    }
    if (n.file==='vfs-open_file' && /::OpenFileAccess::(close|step)$/.test(name)) return {targets:[],floor:128};
    if (n.file==='vfs-request' && /::(execute_request|PreparedRequest::(execute|acquire|open|reserve|drop|cancel|publish))$/.test(name)) {
        return family(/^filesys_adapter::(prepare|copy_path|decode|encode|acquire|drop|reserve|cancel|publish|reserve_reclaim|finish_reclaim)\(/,512,11);
    }
    if (name==='vfs::release' || name==='vfs::detail::forget') return family(/::(forget_cb|reclaim_test_forget)\(/,256);
    if (n.file==='vfs-reclaim' && /^vfs::(complete_reclaim|run_reclaim_batch|.*::reclaim_thread)$/.test(name)) {
        return family(/::(reclaim_test_(step|failed|dispose|hold_step|hold_dispose)|wakeRelease|wakeCompletion)\(|^fs::ext2::write::.*\b(step|failed_job|dispose|volume_commit)\(/,512);
    }
    if (name==='vfs::detail::Mount::discard') return family(/^vfs::invalidate_file\(/);
    if (/^vfs::installed::.*read_cb$/.test(name)) return family(/^fs::ext2::.*::read_cb\(/);
    if (name==='vfs::read_cached') return family(/::(read_cb|testRead)\(/);
    if (/^vfs::read_(at|locked)$/.test(name)) return family(/::(read_cached|read_cb)\(/,1024,2);
    if (/^vfs::(volume::select|register_backend|detail::(acquire|lookup_locked|stat_locked|adopt_node|parent_path)|read_directory|write_locked|create|truncate|remove|rename|stage|publish|commit)$/.test(name)) {
        return family(/^vfs::invalidate_file\(|^vfs::installed::.*::(root_cb|load_cb|stat_cb|lookup_cb|iterate_cb|read_cb)\(|^fs::ext2::(.*::(root_cb|load_cb|forget_cb|stat_cb|lookup_cb|iterate_cb|read_cb|parent_cb|probe_cb|skip_cb)|inspect|write::(create|remove|rename|data|truncate|stage|publish|volume_commit))\(/,1024);
    }
    throw Error(n.id+' unbudgeted indirect call from '+n.name);
}

function limit(n) {
    // One view may own one ext2 data pin. Only the outer release can
    // dispatch to the installed view. P2 is checked when sealing the file.
    if (n.file==='vfs-node' && n.name.startsWith('vfs::release(vfs::Reference<vfs::detail::Node>&,')) return 2;
    if (n.file==='mm-vma' && /::(clipped|search_gap)\(/.test(n.name)) return 32;
    if (n.name==='object_unref') return 3;
    if (n.name.startsWith('object_cleanup_step(') || n.name==='panic' ||
        n.name==='con_put' || n.name.startsWith('put_codepoint(')) return 2;
    return 1;
}

function audit({nodes,flags}) {
    const enabled=key=>flags.includes('-DPAVONIS_'+key+'=1');
    const bridge=enabled('SHELL_BRIDGE'), ram=enabled('RAM_ONLY')&&!enabled('HP')&&!enabled('PROBE');
    function find(prefix) {
        const matches=nodes.filter(n=>prefix.endsWith('(') ? n.name.startsWith(prefix) : n.name===prefix);
        if (matches.length!==1) throw Error('Expected one stack root '+prefix+', found '+matches.length);
        return matches[0];
    }
    const contexts=roots(bridge).map(([label,name,entry])=>({label,node:find(name),entry}));
    const threads=contexts.filter(c=>c.entry===32 && c.label!=='kernel trampoline').map(c=>c.node);
    const irq=find('dispatch_device_irq('), dispatch=find('irq_dispatch');
    if (ram && nodes.some(n=>/::ata_(read|write|flush)\(/.test(n.name))) throw Error('ATA callback in RAM build');
    for (const n of nodes) {
        if (!Number.isInteger(n.peak) || n.peak>MaxFrame) throw Error(n.id+' '+n.name+' frame '+n.peak+' exceeds '+MaxFrame);
        for (const e of n.edges) {
            if (!e.target) e.indirect=callbacks(n,nodes,ram,threads);
        }
    }
    const active=new Map(), memo=new Map();
    function depth(n) {
        if (n.asm) return {bytes:n.bytes,chain:[n.name]};
        const count=active.get(n)||0;
        const label=n.id+' '+n.name.split('(')[0];
        // object_unref cannot restart cleanup while servicing is set.
        if (count && n.name.startsWith('object_cleanup_step(')) return {bytes:0,chain:[]};
        if (count && n.name==='panic') return {bytes:n.peak,chain:[label+' (report guard)']};
        if (count && n.file==='vfs-node' && n.name.startsWith('vfs::release(') &&
            (count!==1 || ![...active.keys()].some(t=>t.file==='vfs-installed' && t.name.includes('::forget_cb('))))
            throw Error('Unbounded node release outside installed view');
        if (count && limit(n)===1) throw Error('Unbounded stack cycle: '+[...active.keys(),n].map(t=>t.id+' '+t.name).join(' -> '));
        if (count>=limit(n)) return {bytes:0,chain:[]};
        const key=n.id+'|'+[...active].filter(([t])=>limit(t)>1).map(([t,c])=>t.id+':'+c).join('|');
        if (memo.has(key)) return memo.get(key);
        active.set(n,count+1);
        let best={bytes:n.peak,chain:[label+' '+n.peak]};
        for (const e of n.edges) {
            const {targets,floor}=e.indirect ?? {targets:[e.target],floor:0};
            let child={bytes:floor,chain:['callback allowance '+floor]};
            for (const t of targets) {
                // This deliberate guard-page fault runs only in the destructive probe.
                if (bridge && t.file==='task-scheduler' && t.name.includes('::overflowStackProbe(')) continue;
                if (e.indirect && count && n.file==='vfs-node' && n.name.startsWith('vfs::release(') &&
                    t.file==='vfs-installed' && t.name.includes('::forget_cb(')) continue;
                const d=depth(t);
                if (d.bytes>=child.bytes) child=d;
            }
            if (e.cost+child.bytes>best.bytes) best={bytes:e.cost+child.bytes,
                chain:[label+' @'+e.pc.toString(16)+' +'+e.cost,...child.chain]};
        }
        if (count) active.set(n,count);
        else active.delete(n);
        memo.set(key,best);
        return best;
    }
    if (bridge) {
        const probe=find('task::{anonymous}::overflowStackProbe(');
        if (probe.bytes<512 || !probe.edges.some(e=>e.target===probe && e.cost>=516) ||
            !find('task_first_entry').edges.some(e=>e.target===probe)) {
            throw Error(probe.id+' guard-page probe lost its recursive 512-byte frame');
        }
    }
    const sites=dispatch.edges.filter(e=>e.target===irq);
    if (!sites.length) throw Error('Missing dispatch_device_irq edge from irq_dispatch');
    const nested=64+Math.max(...sites.map(e=>e.cost))+depth(irq).bytes;
    const reports=contexts.map(({label,node,entry})=>{
        const usage=depth(node);
        const bytes=entry+usage.bytes+nested;
        if (bytes>Limit) throw Error(label+' '+bytes+' exceeds '+Limit+' (IRQ '+nested+')\n'+usage.chain.join('\n'));
        return {label,entry,bytes,remaining:Limit-bytes,unresolved:0,chain:usage.chain};
    });
    return {limit:Limit,frames:nodes.length,inlineTables:nodes.flatMap(n=>n.tables ?? []),
        edges:nodes.reduce((a,n)=>a+n.edges.length,0),
        maxFrame:Math.max(...nodes.map(n=>n.peak)),nested,irqChain:depth(irq).chain,reports};
}

module.exports={audit,roots,callbacks};
if (require.main===module) {
    const [plan,dir]=process.argv.slice(2);
    const graph=load(dir,JSON.parse(fs.readFileSync(plan,'utf8').replace(/^\uFEFF/,'')));
    const report=audit(graph);
    fs.writeFileSync(dir+'.stack.json',JSON.stringify(report,null,2)+'\n');
    console.log(dir,report.frames,'frames, deepest',Math.max(...report.reports.map(r=>r.bytes)),'of',Limit);
}
