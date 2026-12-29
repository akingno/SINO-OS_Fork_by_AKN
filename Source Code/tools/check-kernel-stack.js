const fs = require('node:fs');

const Limit = 6 * 1024;
const MaxFrame = 1024;

function readGraph(files) {
    const nodes = new Map();
    const edges = new Map();
    for (const file of files) {
        for (const line of fs.readFileSync(file, 'utf8').split(/\r?\n/)) {
            const node = line.match(/^node: \{ title: "([^"]+)" label: "(.*)"(?: shape : ellipse)? \}$/);
            if (node) {
                const [, id, label] = node;
                if (line.endsWith('shape : ellipse }')) continue;
                const nameEnd = label.indexOf('\\n');
                const frameStart = label.lastIndexOf('\\n');
                const name = label.slice(0, nameEnd);
                const source = label.slice(nameEnd + 2, frameStart);
                const frame = label.slice(frameStart + 2).match(/^(\d+) bytes \(([^)]+)\)$/);
                if (!frame) throw Error('Unreadable stack usage for ' + name);
                const previous = nodes.get(id);
                if (!previous || previous.bytes < Number(frame[1]) || frame[2] === 'dynamic') {
                    nodes.set(id, {id, name, source, bytes:Number(frame[1]), kind:frame[2]});
                }
                continue;
            }
            const edge = line.match(/^edge: \{ sourcename: "([^"]+)" targetname: "([^"]+)"/);
            if (!edge) continue;
            const [, caller, callee] = edge;
            if (!edges.has(caller)) edges.set(caller, new Set());
            edges.get(caller).add(callee);
        }
    }
    return {nodes, edges};
}

const ramOnly = process.argv[2] === '--ram-only';
const graph = readGraph(process.argv.slice(ramOnly ? 3 : 2));
const ataCallbacks = ['::ata_read(', '::ata_write(', '::ata_flush('];
if (ramOnly && [...graph.nodes.values()].some(n => ataCallbacks.some(method => n.name.includes(method))))
    throw Error('Unexpected ATA callback in RamOnly build');
function find(fragment) {
    const matches = [...graph.nodes.values()].filter(item => item.name.includes(fragment));
    if (matches.length !== 1) throw Error('Expected one stack audit symbol for ' + fragment + ', found ' + matches.length);
    return matches[0].id;
}

// These entries are contracts for bounded indirect calls. A new indirect caller
// must document the callback family and its complete callee budget here.
function indirectBound(node) {
    const {name, source} = node;
    const file = source.replaceAll('\\', '/');
    if (name.includes('completeOwner(')) return depth(find('resumeObjectCleanup(')).bytes;
    if (name.includes('ip_output(')) return depth(find('int loop_tx(')).bytes;
    if (name === 'void net_poll()') return 0; // loopback never installs a poll callback
    if (file.includes('/fs/block_device.cpp:')) {
        const methods = ['MemoryDevice::read_sector('];
        if (!ramOnly) methods.push(...ataCallbacks);
        return Math.max(...methods.map(method => depth(find(method)).bytes));
    }
    // Production OpenFile payloads currently install no notice/cleanup callbacks.
    // Keep a small fixed callback allowance, separate from sleeping BackendOps.
    if (file.includes('/vfs/open_file.cpp:')) return 128;
    if (file.includes('/vfs/request.cpp:')) {
        const adapters = [...graph.nodes.values()].filter(item => item.name.includes('filesys_adapter::') &&
            /::(?:prepare|copy_path|decode|encode|acquire|drop|reserve|cancel|publish|reserve_reclaim|finish_reclaim)\(/.test(item.name));
        return Math.max(512, ...adapters.map(item => depth(item.id).bytes));
    }
    // Last-node release only invokes forget, whose contract forbids I/O/sleep.
    if (name.startsWith('void vfs::release(NodeRef&') || name === 'void vfs::detail::forget(Mount&, u64)') {
        const forget = [...graph.nodes.values()].filter(item =>
            (item.name.includes('fs::ext2::') && item.name.includes('::forget_cb(')) || item.name.includes('::reclaim_test_forget('));
        return Math.max(256, ...forget.map(item => depth(item.id).bytes));
    }
    if (file.includes('/vfs/reclaim.cpp:')) {
        // Core worker step/failure/disposal and the Object fence wake callback.
        const callbacks = [...graph.nodes.values()].filter(item =>
            /::reclaim_test_(?:step|failed|dispose|hold_step|hold_dispose)\(/.test(item.name) || /::wake(?:Release|Completion)\(/.test(item.name) ||
            (item.name.includes('fs::ext2::write::') && /::(?:step|failed_job|dispose|volume_commit)\(/.test(item.name)));
        return Math.max(512, ...callbacks.map(item => depth(item.id).bytes));
    }
    // Immutable page fills only call the backend reader. Count the planner
    // itself on the VFS read edge, never as one of its own callbacks.
    // Writable cache invalidation has a single non-sleeping target. Follow
    // its real AVL removal path, including when discard is inlined into io.
    if (name.includes('vfs::detail::Mount::discard(')) {
        return depth(find('vfs::invalidate_file(')).bytes;
    }
    if (file.includes('/vfs/cached_read.h:') || file.includes('/vfs/cached_read.cpp:')) {
        const readers = [...graph.nodes.values()].filter(item =>
            item.name.includes('vfs::{anonymous}::testRead('));
        return Math.max(depth(find('fs::ext2::{anonymous}::read_cb(')).bytes,
            ...readers.map(item => depth(item.id).bytes));
    }
    if (file.includes('/vfs/io.cpp:') && /vfs::(?:read_at|read_locked)\(/.test(name)) {
        return Math.max(1024, depth(find('vfs::read_cached(')).bytes,
            depth(find('fs::ext2::{anonymous}::read_cb(')).bytes);
    }
    if (file.includes('/vfs/') && file.includes('.cpp:')) {
        // Keep the pre-ext2 adapter bound, but follow every real ext2 callback
        // through block I/O, IRQ waits and allocation. A 1 KiB mock-backend
        // allowance alone no longer covers this production backend.
        const ext2 = [...graph.nodes.values()].filter(item => item.name.includes('fs::ext2::') &&
            /::(?:root_cb|load_cb|forget_cb|stat_cb|lookup_cb|iterate_cb|read_cb|parent_cb|probe_cb|skip_cb)\(|fs::ext2::inspect\(|fs::ext2::write::(?:create|remove|rename|data|truncate|stage|publish|volume_commit)\(/.test(item.name));
        return Math.max(1024, depth(find('vfs::invalidate_file(')).bytes, ...ext2.map(item => depth(item.id).bytes));
    }
    if (name.includes('range_step(')) return 256; // scheduler VMA reclaim index hooks
    throw Error('Unbudgeted indirect call from ' + name + ' at ' + source);
}

// The kernel has no ordinary unbounded recursion on a thread stack. Some
// resource paths form cycles in the compiler graph even though guards and
// ownership eliminate repeated dispatches at runtime.
function recursionLimit(name) {
    if (name.includes('void list_tree(')) return 17; // depth > 16 returns before visiting children
    if (name.includes('int execute(')) return 5; // four script levels plus rejected entry
    if (name.includes('int execute_segment(') || name.includes('int command(')) return 4;
    if (name === 'void panic(const char*, u32, u32)') return 2;
    if (name === 'void con_put(char)' || name === 'void put_codepoint(u32)') return 2; // a tab emits spaces
    if (name.includes('object_unref(')) return 3;
    if (name.includes('object_cleanup_step(')) return 2;
    if (name.includes('::clipped(') || name.includes('::search_gap(')) return 32;
    return 1;
}

const memo = new Map();
function depth(id, active = new Map()) {
    if (id === 'task_switch') return {bytes:20, chain:[id]}; // return address and four registers
    // GCC emits complete/base constructor and destructor aliases for these classes.
    if (!graph.nodes.has(id)) id = id.replace(/([CD])1(?=E)/, '$12');
    const node = graph.nodes.get(id);
    if (!node) throw Error('Missing stack usage for ' + id);
    const count = active.get(id) || 0;
    if (id === 'panic' && count) return {bytes:node.bytes, chain:[node.name]}; // reporting guard
    if (node.name.includes('object_cleanup_step(') && count) return {bytes:0, chain:[]}; // servicing guard
    if (count && recursionLimit(node.name) === 1) {
        const cycle = [...active.keys()].slice([...active.keys()].indexOf(id));
        throw Error('Unbounded stack cycle: ' + [...cycle, id].map(key => graph.nodes.get(key).name).join(' -> '));
    }
    if (count >= recursionLimit(node.name)) return {bytes:0, chain:[]};
    if (node.kind === 'dynamic' || node.bytes > MaxFrame) throw Error('Unbudgeted frame for ' + node.name);
    const cacheKey = id + '|' + [...active].filter(([key]) => recursionLimit(graph.nodes.get(key).name) > 1)
        .map(([key, visits]) => key + ':' + visits).join('|');
    if (memo.has(cacheKey)) return memo.get(cacheKey);
    active.set(id, count + 1);
    let longest = {bytes:0, chain:[]};
    for (const target of graph.edges.get(id) || []) {
        if (graph.nodes.get(target)?.name.includes('overflowStackProbe(')) continue; // isolated destructive boot probe
        const usage = target === '__indirect_call'
            ? {bytes:indirectBound(node), chain:['indirect call']} : depth(target, active);
        if (usage.bytes > longest.bytes) longest = usage;
    }
    if (count) active.set(id, count);
    else active.delete(id);
    const result = {bytes:node.bytes + longest.bytes, chain:[node.name, ...longest.chain]};
    memo.set(cacheKey, result);
    return result;
}

const irq = depth(find('dispatch_device_irq('));
const contexts = [
    ['Ring 3 interrupt', 'void irq_dispatch(', 64], // hardware frame, stub, pushad and C argument
    ['thread first entry', 'task_first_entry()', 24], // synthetic context and C entry
    ['interrupt switch', 'task_irq_tail()', 64],
    ['VFS executor', 'vfs::execute_request(', 0]
];
contexts.push(['kernel init thread', 'void init_thread()', 32]);
if ([...graph.nodes.values()].some(node => node.name.includes('vfs::{anonymous}::firstReader('))) {
    contexts.push(['cache reader probe', 'vfs::{anonymous}::firstReader(', 32]);
}
contexts.push(['VFS reclaim worker', 'void vfs::{anonymous}::reclaim_thread()', 32]);
if ([...graph.nodes.values()].some(node => node.name.includes('void command_thread()'))) {
    contexts.push(['ShellBridge command thread', 'void command_thread()', 32]);
    const workers=[['ShellBridge root worker','void run_bridge_root_thread()'],['ShellBridge launch worker','void run_bridge_launch_thread()']];
    let found=false;
    for(const [label,symbol] of workers){
        if([...graph.nodes.values()].some(node=>node.name.includes(symbol))){contexts.push([label,symbol,32]);found=true;}
    }
    if(!found){throw Error('Missing ShellBridge filesystem worker stack root');}
}
const nested = irq.bytes + graph.nodes.get(find('void irq_dispatch(')).bytes + 64;
for (const [label, root, entry] of contexts) {
    const usage = depth(find(root));
    const bytes = entry + usage.bytes + nested;
    const description = label + ': ' + bytes + ' / ' + Limit + ' bytes (includes ' + nested + ' bytes for IRQ)';
    if (bytes > Limit) throw Error(description + '\n' + usage.chain.join('\n'));
    console.log('Kernel stack budget ' + description);
}

