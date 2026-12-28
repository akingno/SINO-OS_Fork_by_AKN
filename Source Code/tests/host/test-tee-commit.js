const path=require('node:path');
const {runSpecialty}=require('../support/specialty');
const {generate}=require('../../tools/ext2-image');

// A failed reset disables the channel. Keep it out of the redirect VM.
runSpecialty({
    name:'tee-commit',
    cases:[{name:'commit',id:'shell.tee.commit'}],
    volumes(folder) {
        const file=path.join(folder,'tee.img');
        generate({output:file,capacityBytes:16*1024*1024,entries:[{path:'/user',directory:true}]});
        return [{file,ideIndex:1,readonly:false}];
    },
    async run(api) {
        await api.check('commit',async()=>{
            const pid=await api.launch('brokerqa','tee-commit');
            await api.until(()=>api.guestLog().includes('TEE COMMIT ARM'),'tee published');
            await api.command('disktest 2 0',1);
            await api.until(()=>api.guestLog().includes('TEE COMMIT PASS'),'tee rejected failed commit',30000);
            await api.gone(pid);
        });
    }
});
