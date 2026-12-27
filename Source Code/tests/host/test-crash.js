const assert=require('node:assert/strict');
const {runSpecialty}=require('../support/specialty');
const {decode}=require('../../tools/decode-crash');
const cases=['null','cpu','code','stack','chain','broken'].map(name=>({name,id:'task.crash.'+name}));
runSpecialty({name:'crash',cases,async run(api){
    async function fault(mode,kind,extra) {
        const offset=api.guestLog().length;
        const pid=await api.launch('probe','/cr-'+mode);
        await api.gone(pid);
        const log=api.guestLog().slice(offset);
        const match=log.match(/USER crash pid=(0x\w+) tid=(0x\w+) program=probe.xqtb kind=(.*?) vector=(0x\w+) eip=(0x40\w{6})/);
        assert(match,log);
        assert.equal(Number(match[1]),pid);
        assert(Number(match[2])>0);
        assert.equal(match[3],kind);
        if(extra) assert.match(log,extra);
        const trace=log.match(/ trace: (.*)/)[1].trim().split(' ');
        assert.equal(trace[0],match[5]);
        assert(trace.length<=16);
        const decoded=decode(process.argv[2],log);
        assert.match(decoded,/crash_probe\.h:\d+/);
        return {decoded,trace,tid:match[2]};
    }
    for(const {name} of cases) await api.check(name,async()=>{
        switch(name) {
        case 'null':
            await fault('read','bad memory access',/address=0x00000000 read/);
            await fault('write','bad memory access',/address=0x00000000 write/); break;
        case 'cpu':
            await fault('div','divide error'); await fault('ud','illegal instruction'); break;
        case 'code': await fault('code','bad memory access',/address=0x40000020 write/); break;
        case 'stack': {
            const main=await fault('main','stack exhausted',/address=0x80004... write/);
            const worker=await fault('worker','stack exhausted',/address=0x\w+ write/);
            assert.notEqual(main.tid,worker.tid); break;
        }
        case 'chain': assert.match((await fault('chain','illegal instruction')).decoded,/leaf[\s\S]*middle[\s\S]*outer/); break;
        case 'broken': assert.equal((await fault('broken','illegal instruction')).trace.length,1); break;
        }
    });
}});
