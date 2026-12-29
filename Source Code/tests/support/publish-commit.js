const path=require('node:path');
const {runSpecialty}=require('./specialty');
const {generate}=require('../../tools/ext2-image');

// A failed reset disables the channel. Keep it out of the redirect VM.
module.exports=function testCommit(program) {
    const marker=program.toUpperCase()+' COMMIT ';
    return runSpecialty({
        name:program+'-commit',
        cases:[{name:'commit',id:'shell.'+program+'.commit'}],
        volumes(folder) {
            const file=path.join(folder,program+'.img');
            generate({output:file,capacityBytes:16*1024*1024,entries:[{path:'/user',directory:true}]});
            return [{file,ideIndex:1,readonly:false}];
        },
        async run(api) {
            await api.check('commit',async()=>{
                const pid=await api.launch('brokerqa',program+'-commit');
                await api.until(()=>api.guestLog().includes(marker+'ARM'),program+' published');
                await api.command('disktest 2 0',1);
                await api.until(()=>api.guestLog().includes(marker+'PASS'),program+' rejected failed commit',30000);
                await api.gone(pid);
            });
        }
    });
};
