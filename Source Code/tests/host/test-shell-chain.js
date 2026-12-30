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
            ...['logs/b.txt','logs/a b.txt','logs/.hidden.txt','logs/sub/a1.txt',
                'logs/sub/a2.txt','logs/sub/x;y','operands/-r','operands/--','operands/tree/sentinel']
                .map(name=>({path:'/user/'+name,data:Buffer.from('ok\n')})),
            ...Array.from({length:530},(_,i)=>({path:'/user/wide/f'+i,data:Buffer.alloc(0)})),
            {path:'/user/src',data:Buffer.from('key x\nskip\n')},
            {path:'/lost+found',directory:true,reserveBytes:12288}
        ]});
        return [{file,ideIndex:1,readonly:false}];
    },
    async run(api) {
        const baseline=await api.resources();
        const pid=await api.launch('brokerqa','chain');
        for(const name of names) await api.check(name,async()=>{
            const marker='CHAIN '+name.toUpperCase()+' PASS';
            await api.until(()=>api.guestLog().includes(marker),marker,name==='lists'?90000:30000);
            if(name==='lists') assert(api.guestLog().includes('LIST INTERRUPT QUEUED'));
            if(name!=='slots') return;
            await api.gone(pid);
            const counts=api.guestLog().match(/handles before (\d+)\s+handles peak (\d+)\s+handles capacity (\d+)\s+probe issues (\d+)/);
            assert(counts,'measured local handle occupancy');
            const before=Number(counts[1]),peak=Number(counts[2]);
            assert.equal(peak,before+5,'leader, downstream writer, pipe pair and intermediate WAIT');
            const capacity=Number(counts[3]),probeIssues=Number(counts[4]);
            assert(peak<=capacity && before>=9 && probeIssues>=9*(capacity-peak));
            const samples=Array.from(api.guestLog().matchAll(/CHAIN POOLS (\w+)((?: 0x[\da-f]+){9})/gi),m=>{
                const [group,members,handles,processes,retiring,completions,objects,pipes,freePages]=
                    m[2].trim().split(' ').map(Number);
                return {phase:m[1],group,members,handles,processes,retiring,completions,objects,pipes,freePages};
            });
            const run=samples.find(s=>s.phase==='run' && s.members===9);
            assert(run && run.pipes>=8 && run.handles===before+1,'only leader WAIT kept by Shell');
            const chain=samples.filter(s=>s.group===run.group);
            assert.equal(chain.filter(s=>s.phase==='build').length,8);
            assert.deepEqual(chain.filter(s=>s.phase==='exit').map(s=>s.members),[8,7,6,5,4,3,2,1,0]);
            assert(chain.some(s=>s.phase==='prompt' && s.handles===before),'leader WAIT released');
            await api.until(async()=>!(await api.processes()).length,'all session members reaped');
            const cleanup=await api.resources();
            assert.equal(cleanup.liveObjects,baseline.liveObjects);
            assert.equal(cleanup.objectReferences,baseline.objectReferences);
            fs.writeFileSync(path.join(process.argv[2],'chain-handles.json'),
                JSON.stringify({before,peak,capacity,probeIssues,baseline,chain,cleanup},null,2)+'\n');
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
