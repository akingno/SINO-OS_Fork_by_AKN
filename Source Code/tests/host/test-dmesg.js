const {runSpecialty}=require('../support/specialty');
const {decode}=require('../../tools/decode-crash');
const assert=require('node:assert/strict');
runSpecialty({
    name:'dmesg',
    cases:['shell','wrap'].map(name=>({name,id:'log.dmesg.'+name})),
    async run(api) {
        await api.check('shell',async()=>{
            const pid=await api.launch('brokerqa','dmesg');
            await api.gone(pid);
            assert(api.guestLog().includes('DMESG SHELL PASS'));
            assert.match(api.guestLog(), /\[ERROR\] task user-fault pid=(0x[0-9A-F]{8})\nUSER crash pid=\1 /);
            assert.match(decode(process.argv[2],api.guestLog()),/probe\.cpp:\d+/);
        });
        await api.check('wrap',async()=>{
            await api.native('probe','/log-wrap','LOG WRAP PASS');
        });
    }
});
