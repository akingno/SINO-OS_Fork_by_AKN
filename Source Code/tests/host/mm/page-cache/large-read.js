// Opt-in measurement. No timing threshold is used for correctness.
const assert = require('node:assert/strict');
const path = require('node:path');
const fs = require('node:fs');
const {generate} = require('../../../../tools/ext2-image');
const {runSpecialty} = require('../../../support/specialty');
const trim = require('../../../support/trim-cache');
const MiB = 1024 * 1024, size = 16 * MiB, chunks = 8;
const expected = [];
const four = process.argv[2] === '--4k';
if (four) process.argv.splice(2,1);
const blockSize = four ? 4096 : 1024;
const name = four ? 'large-read-4k' : 'large-read';
const metrics = ['sectors','readyIRQs','sleeps','contentReads','metadataReads','blocks','len1K','len4K','len64K','other'];
let imageHash;

function volumes(folder) {
    const file = path.join(folder,'scan.img');
    const data = Buffer.alloc(size);
    let seed = 51;
    for (let i = 0; i < chunks; ++i) {
        let hash = 2166136261;
        for (let j = i * size/chunks; j < (i+1)*size/chunks; ++j) {
            seed = (Math.imul(seed,1664525) + 1013904223) >>> 0;
            data[j] = seed >>> 24;
            hash = Math.imul(hash ^ data[j],16777619) >>> 0;
        }
        expected.push(hash);
    }
    generate({output:file, system:four, capacityBytes:32*MiB, entries:[
        {path:'/user/scan.bin', data}, {path:'/lost+found',directory:true,reserveBytes:12288}
    ]});
    // The 4 KiB writer uses system geometry. This single-group private fixture
    // needs the data label in its only superblock.
    if (four) {
        const label = Buffer.alloc(16);
        label.write('PAVO');
        const fd = fs.openSync(file,'r+');
        try { fs.writeSync(fd,label,0,label.length,1024+120); } finally { fs.closeSync(fd); }
    }
    imageHash = require('../../../../tools/hash-file')(file);
    return [{file,ideIndex:1,readonly:false}];
}

// Independent histogram from the fixed scan.bin inode, including index/group
// gaps and the final short DRQ of each command. Keys are sectors, not bytes.
const contentRuns = four ? {32:4,96:4,128:252} : {24:64,26:1,44:1,84:1,102:1,104:64,128:190};
async function scan(command, mode) {
    const sample = {mode, ms:0, commands:0, content:0, hits:0, pages:0, metadata:0};
    for (let i = 0; i < chunks; ++i) {
        const output = await command('mmtest-cache-scan ' + i + ' ' + Number(mode === 'direct'));
        const words = output.trim().split(/\s+/).map(Number);
        assert.equal(words.length,11+metrics.length);
        metrics.forEach((key,j) => { sample[key] = (sample[key] || 0) + words[11+j]; });
        const [error,lo,hi,cycles,commands,bytes,hits,pages,meta,hash,block] = words;
        assert.equal(error,0,'read_benchmark.inc line');
        assert.equal(hash,expected[i]);
        assert.equal(block,blockSize);
        assert(cycles > 0);
        sample.ms += 10 * (hi * 2**32 + lo) / cycles;
        sample.commands += commands;
        sample.content += bytes;
        sample.hits += hits;
        sample.pages = Math.max(sample.pages,pages);
        sample.metadata = Math.max(sample.metadata,meta);
    }
    assert.equal(sample.content + sample.hits*4096,size);
    if (mode === 'direct') { assert.equal(sample.pages,0); }
    if (mode === 'hot') { assert.equal(sample.content,0); }
    if (mode === 'cold' || mode === 'direct') { assert.equal(sample.content,size); }
    assert.equal(sample.blocks*blockSize,sample.content);
    assert.equal(sample.contentReads,sample.len1K+sample.len4K+sample.len64K+sample.other);
    // Fixed scan.img layout: split on 64 KiB boundaries, index and group gaps.
    const active = mode !== 'hot';
    assert.equal(sample.contentReads,active ? (four ? 260 : 322) : 0);
    assert.equal(sample.len64K,active ? (four ? 252 : 190) : 0);
    assert.equal(sample.len1K+sample.len4K,0);
    assert.equal(sample.metadataReads,active ? (four ? 451 : 571) : 0);
    const group = Number((await command('ata-groups')).trim().split(/\s+/)[1]);
    sample.group = group;
    assert.equal(group,16,'grouped QEMU read required, unexpected fallback');
    const expectedIRQs = Object.entries(contentRuns).reduce((n,[sectors,count]) =>
        n + count*Math.ceil(Number(sectors)/group),0) + sample.metadataReads*Math.ceil(blockSize/512/group);
    assert.equal(sample.readyIRQs,active ? expectedIRQs : 0);
    assert.equal(sample.commands,sample.contentReads+sample.metadataReads);
    assert.equal(sample.sectors,(sample.content+sample.metadataReads*blockSize)/512);
    if (mode === 'hot') assert.equal(sample.commands,0);
    return sample;
}

runSpecialty({name, memoryMiB:4096, volumes,
    cases:[{id:'memory.page-cache.'+name, name:'sequential'}],
    async run({check,command,directory}) {
        await check('sequential',async item => {
            item.imageHash = imageHash;
            item.blockSize = blockSize;
            item.group = Number((await command('ata-groups')).trim().split(/\s+/)[1]);
            assert.equal(item.group,16,'SET MULTIPLE MODE did not enable 16 sectors');
            const rows = item.samples = [];
            async function direct() {
                await trim(command);
                rows.push(await scan(command,'direct'));
            }
            for (let i=0; i<3; ++i) {
                if (i !== 1) { await direct(); }
                await trim(command);
                rows.push(await scan(command,'cold'),await scan(command,'hot'));
                if (i === 1) { await direct(); }
            }
            await trim(command);
            await command('mmtest-cache-window 1024');
            try {
                rows.push(await scan(command,'limited-first'),await scan(command,'limited-repeat'));
            } finally {
                await trim(command);
                await command('mmtest-cache-window 0');
            }
            const lines = ['# Sequential VFS reads','',
                'Build ' + path.basename(path.dirname(directory)) + ', 4096 MiB RAM, 16 MiB ext2 file, 64 KiB requests, ' + blockSize/1024 + ' KiB ext2 blocks, 4 KiB cache pages.',
                'READ MULTIPLE: '+item.group+' sectors/DRQ, no fallback. Setup IRQ excluded.',
                'Guest TSC calibrated at 100 Hz. Excludes open, close and hashing. Host and QEMU caches were left intact.',
                'Direct bypasses file pages. Limited caps content at 4 MiB. Cache sizes sampled every 2 MiB.','',
                '| Mode | ms | MiB/s | ATA commands | Content bytes | Page hits | Content pages | Metadata pages | ' + metrics.join(' | ') + ' |',
                '| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |' + ' ---: |'.repeat(metrics.length)];
            for (const r of rows) {
                lines.push('| ' + [r.mode,r.ms.toFixed(3),(16e3/r.ms).toFixed(1),r.commands,r.content,r.hits,r.pages,r.metadata,...metrics.map(k=>r[k])].join(' | ') + ' |');
            }
            fs.writeFileSync(path.join(path.dirname(directory),name+'-measurements.md'),lines.join('\n')+'\n');
        });
    }
});
