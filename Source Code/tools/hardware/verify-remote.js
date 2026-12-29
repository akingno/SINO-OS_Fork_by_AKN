// Offline checks for the two-boot HP acceptance transcript. No COM or VM access.
'use strict';
const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const {analyze}=require('./capture'),{Decoder,volume,T}=require('./link');
const hash=require('../hash-file');
const ids=['capture','commands','disconnect','cold'];
if(process.argv[2]==='--list'){console.log(ids.join('\n'));process.exit(0);}
const dir=path.resolve(process.argv[2]),file=x=>path.join(dir,x);
const read=x=>fs.readFileSync(file(x));
const records=x=>read(x).toString().trim().split(/\r?\n/).map(s=>JSON.parse(s));
const report={buildId:JSON.parse(read('manifest.json')).buildId,result:'FAIL',cases:[]};
const tests={
    capture(){
        const text=[];
        const d=new Decoder(p=>{if(p.type===T.log&&!p.id)text.push(p.body);},b=>text.push(b));
        const raw=read('wire.bin');
        for(let i=0;i<raw.length;i+=17)d.push(raw.subarray(i,i+17));
        assert(Buffer.concat(text).equals(read('serial.bin')));
        const a=analyze(dir);
        assert.deepEqual(a.boots.map(b=>b.buildId),[report.buildId,report.buildId]);
        assert.equal(a.issues.length+a.crashes.length,0);
        assert.equal(read('serial.bin').toString().split('HP SAFE TO POWER OFF').length,3);
    },
    commands(r){
        for(const [i,arg,match] of [[0,'ps',/(?:pvsh|gsh)\.xqtb/],[1,'free',/KiB/],[2,'echo alpha | grep alpha',/^alpha\n$/],
            [3,'cat missing-hp-file',/^$/],[6,'wc -c hp146.bin',/4097/],[10,'pwd',/^\/home\/user\n$/],[14,'wc -c hp146.bin',/4097/]]){
            const p=r[i];
            assert.equal(p.arg,arg);assert.equal(p.status,0);assert.equal(p.exit,i===3?1:0);
            assert.equal(p.truncated,0);assert.equal(p.reason,1);
            assert.match(Buffer.from(p.stdout,'base64').toString(),match);
            assert.equal(!!p.stderr,i===3);
        }
    },
    disconnect(r){
        assert.equal(r[9].error,'timeout');assert.equal(r[9].unknown,true);
        assert.equal(r[9].arg,'/home/user/hp146-partial.bin');
        assert.equal(r[11].arg,r[9].arg);assert.match(r[11].error,/status -4 /);
        const frames=records('frames.jsonl'),cancel=frames.find(p=>p.direction==='tx'&&p.type===T.cancel);
        const sent=frames.filter(p=>p.direction==='tx'&&p.session===cancel.session);
        assert.equal(sent.filter(p=>p.type===T.put).length,1);
        assert(!sent.some(p=>p.type===T.fin));
        const blocks=sent.filter(p=>p.type===T.data);
        assert(blocks.at(-1).seq>1 && blocks.slice(-4).every(p=>p.seq===blocks.at(-1).seq));
        assert.equal(r[12].arg,'/boot/about.txt');assert.equal(r[12].sha256,hash(file('about.txt')));
    },
    cold(r){
        assert.equal(r.length,15);
        assert.equal(r[4].sha256,'c04735bae4981b202c6d6a2b7924cbe85d8fcd01845d36b6fe1246af7c6dc21a');
        assert.equal(r[5].publication,2);assert.match(r[8].error,/status -10 /);
        report.sha256=hash(file('source.bin'));
        for(const [i,name] of [[5,'source.bin'],[7,'warm.bin'],[13,'cold.bin']]){
            const p=r[i];
            assert.equal(p.generation,i===13?2:1);
            assert.equal(p.volume,volume);assert.equal(p.build,report.buildId);
            assert.equal(p.bytes,4097);assert.equal(p.arg,'/home/user/hp146.bin');
            assert.equal(p.sha256,report.sha256);assert.equal(hash(file(name)),report.sha256);
        }
        assert.notEqual(r[7].session,r[13].session);
    }
};
try {
    const requests=records('requests.jsonl');
    for(const id of ids){
        const item={id:'hp.remote.'+id,result:'FAIL'};
        report.cases.push(item);tests[id](requests);item.result='PASS';
    }
    report.result='PASS';
}catch(e){report.error=e.stack;process.exitCode=1;}
finally{fs.writeFileSync(file('remote-report.json'),JSON.stringify(report,null,2));}
