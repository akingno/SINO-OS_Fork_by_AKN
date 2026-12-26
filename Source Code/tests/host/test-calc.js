const {runSpecialty}=require('../support/specialty');
runSpecialty({
    name:'calc',
    cases:[{id:'shell.calc.expression',name:'expression'}],
    async run(api) {
        await api.check('expression',async()=>{
            const pid=await api.launch('brokerqa','calc');
            await api.until(()=>api.guestLog().includes('CALC PASS'),'real calc session',90000);
            await api.gone(pid);
        });
    }
});
