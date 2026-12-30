// Summarize an explicit, already verified measurement file. Never pick a run.
'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs');
const [file,...extra]=process.argv.slice(2);
assert(file && !extra.length,'Pass the exact report JSON path');
const report=JSON.parse(fs.readFileSync(file,'utf8'));
assert.equal(report.result,'PASS');
assert(report.cases.length && report.cases.every(c=>c.result==='PASS'));
console.log(report.buildId);
if (report.measurements) console.log(report.measurements);
function range(values) {
    const v=[...values].sort((a,b)=>a-b);
    assert(v.length && v.every(Number.isFinite));
    return [v[Math.floor(v.length/2)],v[0],v.at(-1)].map(x=>Number(x.toFixed(3)));
}
for (const item of report.cases) {
    if (item.name==='sequential' || item.id?.endsWith('large-read') || item.id?.endsWith('large-read-4k')) {
        assert.equal(item.samples.length,11);
        console.log(item.blockSize,item.imageHash);
        for (const mode of ['direct','cold','hot','limited-first','limited-repeat']) {
            const rows=item.samples.filter(r=>r.mode===mode);
            assert.equal(rows.length,mode.startsWith('limited') ? 1 : 3);
            assert(rows.every(r=>r.ms>0 && r.group===16 && r.content+r.hits*4096===16777216));
            const r=rows[0];
            console.log(mode,JSON.stringify({ms:range(rows.map(r=>r.ms)),MiBs:range(rows.map(r=>16000/r.ms)),
                sleeps:range(rows.map(r=>r.sleeps)),commands:r.commands,irq:r.readyIRQs,hits:r.hits,pages:r.pages}));
        }
    } else if (item.id.startsWith('read.')) {
        const wc=item.samples.filter(s=>s.cmd==='wc rows');
        if (wc.length>=3) {
            const repeat=wc.slice(-3);
            console.log(item.id,'wc ms',range(repeat.map(s=>s.ms)),'key ms',range(repeat.flatMap(s=>s.keys)),
                'key count',repeat.flatMap(s=>s.keys).length,
                'sampled page drop',range(repeat.map(s=>s.free0-s.minFree)),
                'net page drop',range(repeat.map(s=>s.free0-s.free1)),
                'cancel',item.samples.find(s=>s.cancel)?.cancel,'progress',item.progress?.at(-1));
        }
        if (item.id.endsWith('filters')) {
            console.log('first wc',wc[0].ms);
            for(const cmd of new Set(item.samples.map(s=>s.cmd))) {
                const rows=item.samples.filter(s=>s.cmd===cmd).slice(-3);
                console.log(cmd,range(rows.map(s=>s.ms)), 'first',rows.every(s=>s.first===null)?'none':range(rows.map(s=>s.first))[0],
                    'LF',rows[0].lines,'sampled page drop',range(rows.map(s=>s.free0-s.minFree)),
                    'bytes',rows[0].bytes,'regions',range(rows.map(s=>s.regions))[0],
                    'display estimate',range(rows.map(s=>s.estimatedDisplayBytes))[0]);
            }
        }
    } else {
        console.log(item.id,JSON.stringify(item.samples));
    }
}
