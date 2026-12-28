// Opt-in comparison. Timing is evidence for tuning, never a pass threshold.
const assert=require('node:assert/strict');
const fs=require('node:fs'),path=require('node:path');
const {runSpecialty}=require('../support/specialty');
const {RunSession}=require('../../tools/run-channel');
const cases=['pair','slow','chain'].map(name=>({id:'pipes.capacity.'+name,name}));
const median=xs=>xs.slice().sort((a,b)=>a-b)[1];
runSpecialty({
  name:'pipe-capacity',cases,
  async run(api) {
    const session=new RunSession(api.channel);
    const limits=await session.hello();
    assert.equal(limits[5],4096);
    const clock=Number((await api.memory(api.symbols.task_cycles_per_tick,8)).readBigUInt64LE());
    assert(clock>0);
    const rows=[];
    async function sample() {
      const values=[];
      for (const key of ['pipe_pages_allocated','pipe_pages_live','pipe_read_blocks','pipe_write_blocks'])
        values.push(await api.value(key));
      return values;
    }
    for (const {name} of cases) await api.check(name,async()=>{
      const variants=[];
      for (const chunk of [4,64]) for (const capacity of [4,16,64]) variants.push({chunk,capacity});
      for (let round=0;round<3;round++) for (let i=0;i<variants.length;i++) {
        const {capacity,chunk}=variants[(i+2*round)%variants.length];
        const before=await sample();
        const r=await session.run('/boot/fstest.xqtb',['c-stream-measure',name,String(capacity),String(chunk)],
          Buffer.alloc(0),{timeoutTicks:3000});
        assert.equal(r.reason,1); assert.equal(r.code,0,r.stderr.toString()); assert(!r.incomplete);
        assert.equal(r.stdout.length,24);
        const stages=name==='chain'?8:2;
        const [bytes,count,cap,request]=[8,12,16,20].map(at=>r.stdout.readUInt32LE(at));
        assert.deepEqual([bytes,count,cap,request],[1048576+173,stages,capacity*1024,chunk*1024]);
        const after=await sample();
        // All rings are allocated together before the timed start. Exclude
        // Run's three one-page pipes from the allocation delta.
        const pages=((after[0]-before[0])>>>0)-3;
        assert.equal(pages,(stages-1)*capacity/4);
        assert.equal(after[1],before[1],'all pipe data pages returned');
        const ms=Number(r.stdout.readBigUInt64LE())*10/clock;
        rows.push({name,round,capacity,chunk,bytes,ms,pages,residual:after[1]-before[1],
          reads:(after[2]-before[2])>>>0,writes:(after[3]-before[3])>>>0});
      }
    });
    const lines=['# Pipe capacity comparison','',api.build.buildId+' / 1 vCPU / 100 Hz / '+clock+' cycles per tick',
      '','1,048,749 bytes verified per trial. Three trials per cell. Times include pattern generation, byte checks and joins.',
      'Slow reader yields one tick per 64 KiB. Blocks count initial read/write waits due to backpressure.',
      '','| Path | Request KiB | Ring KiB | ms (three trials) | Median ms | Read / write blocks (medians) | Peak / residual pages |',
      '|---|---:|---:|---|---:|---|---|'];
    for (const r of rows.filter(row=>!row.round)) {
      const group=rows.filter(x=>x.name===r.name && x.chunk===r.chunk && x.capacity===r.capacity);
      const mid=key=>median(group.map(x=>x[key]));
      lines.push('| '+[r.name,r.chunk,r.capacity,group.map(x=>x.ms.toFixed(2)).join(', '),mid('ms').toFixed(2),
        mid('reads')+' / '+mid('writes'),r.pages+' / '+r.residual].join(' | ')+' |');
    }
    const output=path.join(path.dirname(api.directory),'pipe-capacity-measurements');
    fs.writeFileSync(output+'.md',lines.join('\n')+'\n');
    fs.writeFileSync(output+'.json',JSON.stringify({clock,rows},null,2));
  }
});
