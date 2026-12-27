// A private raw disk with deterministic bytes and three persistent read errors.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const {runSpecialty} = require('../support/specialty');
const media = Buffer.alloc(512 * 1024);
for (let i = 4096; i < media.length; ++i) media[i] = (i * 37 + (i >>> 9)) & 255;
const names = ['batches','end','unaligned','prefix','early','reset'];
runSpecialty({
    name:'ata-read',
    cases:names.map(name => ({id:'storage.ata-read.'+name,name})),
    volumes(folder) {
        const file = path.join(folder,'raw.img');
        fs.writeFileSync(file,media);
        return [{file,ideIndex:1,readonly:false,faultSectors:[512,532,551]}];
    },
    async run({command,check}) {
        async function read(offset,bytes,commands,sectors,mode=0,status=0,confirmed=bytes) {
            const output = await command(['ata-sample',offset,bytes,mode].join(' '));
            const words = output.trim().split(/\s+/).map(Number);
            let hash = 2166136261;
            for (const b of media.subarray(offset,offset+confirmed)) hash = Math.imul(hash^b,16777619) >>> 0;
            assert.equal(words.length,7);
            assert.deepEqual(words.slice(0,5),[status,confirmed,hash,commands,sectors]);
            assert.equal(words[5],sectors + Number(mode === 2));
            return words[6];
        }
        await check('batches',async () => {
            for (const n of [1,2,8,127,128]) await read(64*512,n*512,1,n);
        });
        await check('end',async () => {
            await read(media.length-512,512,1,1);
            await read(media.length-512,1024,0,0,0,2,0);
        });
        await check('unaligned',() => read(64*512+17,65536,3,129));
        await check('prefix',async () => {
            for (const [start,done] of [[512,0],[528,4],[544,7]]) {
                await read(start*512,4096,1,done,0,1,done*512);
                await read(64*512,4096,1,8);
            }
        });
        await check('early',async () => {
            // Deliberately let the second IRQ arrive before the second wait.
            assert((await read(64*512,1024,1,2,1)) <= 1);
        });
        await check('reset',async () => {
            await read(64*512,4096,1,1,2,1,512);
            await read(64*512,4096,1,8);
        });
    }
});
