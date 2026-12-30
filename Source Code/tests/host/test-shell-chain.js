const assert=require('node:assert/strict'), path=require('node:path'), fs=require('node:fs');
const {runSpecialty}=require('../support/specialty');
const {generate}=require('../../tools/ext2-image');
const names=['lists','builtins','merge','rollback','slots'];
runSpecialty({
    name:'shell-chain',
    cases:names.map(name=>({name,id:'shell.chain.'+name})),
    volumes(folder) {
        const file=path.join(folder,'chain.img');
        generate({output:file,capacityBytes:16*1024*1024,entries:[
            {path:'/user/src',data:Buffer.from('key x\nskip\n')},
            {path:'/lost+found',directory:true,reserveBytes:12288}
        ]});
        return [{file,ideIndex:1,readonly:false}];
    },
    async run(api) {
        const pid=await api.launch('brokerqa','chain');
        for(const name of names) await api.check(name,async()=>{
            const marker='CHAIN '+name.toUpperCase()+' PASS';
            await api.until(()=>api.guestLog().includes(marker),marker,30000);
            if(name==='lists') assert(api.guestLog().includes('LIST INTERRUPT QUEUED'));
            if(name!=='slots') return;
            await api.gone(pid);
            const counts=api.guestLog().match(/handles before (\d+)\s+handles peak (\d+)/);
            assert(counts,'measured local handle occupancy');
            const before=Number(counts[1]),peak=Number(counts[2]);
            assert.equal(peak,before+5,'leader, downstream writer, pipe pair and intermediate WAIT');
            const budget=api.guestLog().match(/handles capacity (\d+)\s+probe issues (\d+)/);
            assert(budget,'capacity and measurement overhead');
            const capacity=Number(budget[1]),probeIssues=Number(budget[2]);
            assert(peak<=capacity && before>=7 && probeIssues>=capacity-before);
            fs.writeFileSync(path.join(process.argv[2],'chain-handles.json'),JSON.stringify({before,peak,capacity,probeIssues})+'\n');
            const save=await api.launch('brokerqa','chain-save');
            await api.until(()=>api.guestLog().includes('EXT2 COMMIT ARM'),'all writers reaped');
            await api.command('disktest 2 0',1);
            try {
                await api.until(()=>api.guestLog().includes('CHAIN SAVE PASS'),'exit failure returns to prompt');
                await api.gone(save);
            } finally { await api.command('disktest 0 0'); }
        });
    }
});
