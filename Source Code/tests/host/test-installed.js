const assert = require('node:assert/strict');
const {runSpecialty} = require('../support/specialty');
const {RunSession} = require('../../tools/run-channel');
const cases = ['approval','namespace','seal','replay','shell'].map(name=>({name,id:'installed.'+name}));
runSpecialty({name:'installed',cases,async run(api) {
    const session = new RunSession(api.channel);
    await session.hello();
    const app = '/installed/hello-dev.xqtb';
    async function probe(mode,status) {
        assert.equal((await api.command('installtest '+mode)).trim(),String(status),mode);
    }
    await api.check('approval',async()=>{
        await probe('size',3);
        await probe('digest',3);
        await probe('format',1);
        await assert.rejects(session.start(app,[]),e=>e.guestStatus===-4);
    });
    await api.check('namespace',async()=>{
        await probe('system',10);
        await probe('role',10);
        await probe('path',1);
    });
    await api.check('seal',async()=>{
        await probe('publish',0);
        await assert.rejects(session.start('/home/user/hello-dev.xqtb',[]),e=>e.guestStatus===-3);
    });
    await api.check('replay',()=>probe('replay',10));
    await api.check('shell',async()=>{
        const offset = api.guestLog().length;
        await api.launch('brokerqa','elf-installed');
        await api.until(()=>api.guestLog().slice(offset).includes('ELF SHELL PASS'),'installed shell',60000);
    });
}});
