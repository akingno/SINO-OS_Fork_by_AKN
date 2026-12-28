const assert=require('node:assert/strict');
const {runSpecialty}=require('../support/specialty');
runSpecialty({
    name:'shell-lists',
    cases:['logic','handoff'].map(name=>({name,id:'shell.lists.'+name})),
    async run(api) {
        const pid=await api.launch('brokerqa','lists');
        await api.check('logic',async()=>{
            await api.until(()=>api.guestLog().includes('LIST LOGIC PASS'),'short circuit and expansion',30000);
        });
        await api.check('handoff',async()=>{
            await api.until(()=>api.guestLog().includes('LIST HANDOFF PASS'),'interrupt between commands');
            assert(api.guestLog().includes('LIST INTERRUPT QUEUED'));
            await api.gone(pid);
        });
    }
});
