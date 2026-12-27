// Opt-in measurement. No timing threshold is used for correctness.
const assert = require('node:assert/strict');
const path = require('node:path');
const fs = require('node:fs');
const {generate} = require('../../../../tools/ext2-image');
const {runSpecialty} = require('../../../support/specialty');
const trim = require('../../../support/trim-cache');
const MiB = 1024 * 1024, size = 16 * MiB, chunks = 8;
const expected = [];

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
    generate({output:file, capacityBytes:32*MiB, entries:[
        {path:'/user/scan.bin', data}, {path:'/lost+found',directory:true,reserveBytes:12288}
    ]});
    return [{file,ideIndex:1,readonly:false}];
}

async function scan(command, mode) {
    const sample = {mode, ms:0, commands:0, content:0, hits:0, pages:0, metadata:0};
    for (let i = 0; i < chunks; ++i) {
        const output = await command('mmtest-cache-scan ' + i + ' ' + Number(mode === 'direct'));
        const words = output.trim().split(/\s+/).map(Number);
        assert.equal(words.length,11);
        const [error,lo,hi,cycles,commands,bytes,hits,pages,meta,hash,block] = words;
        assert.equal(error,0,'read_benchmark.inc line');
        assert.equal(hash,expected[i]);
        assert.equal(block,1024);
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
    return sample;
}

runSpecialty({name:'large-read', memoryMiB:4096, volumes,
    cases:[{id:'memory.page-cache.large-read', name:'sequential'}],
    async run({check,command,directory}) {
        await check('sequential',async item => {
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
                'Build ' + path.basename(path.dirname(directory)) + ', 4096 MiB RAM, 16 MiB ext2 file, 64 KiB requests, 1 KiB ext2 blocks, 4 KiB cache pages.',
                'Guest TSC calibrated at 100 Hz. Excludes open, close and hashing. Host and QEMU caches were left intact.',
                'Direct bypasses file pages. Limited caps content at 4 MiB. Cache sizes sampled every 2 MiB.','',
                '| Mode | ms | MiB/s | Device reads | Content bytes | Page hits | Content pages | Metadata pages |',
                '| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |'];
            for (const r of rows) {
                lines.push('| ' + [r.mode,r.ms.toFixed(3),(16e3/r.ms).toFixed(1),r.commands,r.content,r.hits,r.pages,r.metadata].join(' | ') + ' |');
            }
            fs.writeFileSync(path.join(path.dirname(directory),'large-read-measurements.md'),lines.join('\n')+'\n');
        });
    }
});
