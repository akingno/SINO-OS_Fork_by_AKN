const assert=require('node:assert/strict'), path=require('node:path'), fs=require('node:fs');
const {runSpecialty}=require('../support/specialty');
const {generate}=require('../../tools/ext2-image');
const names=['bind','filters','stat','grouping','tee','order','lines','feedback','failure'];
runSpecialty({
    name:'shell-redirect',
    cases:names.map(name=>({name,id:'shell.redirect.'+name})),
    volumes(folder) {
        const file=path.join(folder,'redirect.img');
        const padding=Buffer.alloc(14*1024*1024,120);
        padding.write('p\n');
        padding.write('\n\n',65535);
        padding.write('\nz\n',padding.length-3);
        generate({output:file,capacityBytes:16*1024*1024,entries:[
            {path:'/user/groups',data:Buffer.from('b\na\nb\n')},
            {path:'/user/prefix',data:Buffer.from('ab\na\n\nab\nA')},
            {path:'/user/repeated',data:Buffer.from(('r'.repeat(65537)+'\n').repeat(2)+'q\n')},
            {path:'/user/many-lf',data:Buffer.alloc(500000,10)},
            {path:'/user/raw',data:Buffer.from([255,10,97,13,10,97,0,10,97,10,97])},
            {path:'/user/chunk',data:Buffer.from('T'.repeat(1024)+'U'.repeat(3072))},
            {path:'/user/short',data:Buffer.alloc(0)},
            {path:'/user/reserve',data:Buffer.alloc(1024,82)},
            {path:'/user/rows',data:Buffer.from('x\n'.repeat(32))},
            {path:'/user/padding',data:padding},
            {path:'/user/no-lf',data:Buffer.from('a\nb')},
            {path:'/user/lf',data:Buffer.from('a\nb\n')},
            {path:'/user/blanks',data:Buffer.from('\n\n')},
            {path:'/user/part1',data:Buffer.from('ab')},
            {path:'/user/part2',data:Buffer.from('cd\n')},
            {path:'/user/boundary',data:Buffer.from('x'.repeat(65535)+'aB\0Cd\nlast')},
            {path:'/lost+found',directory:true,reserveBytes:12288}
        ]});
        return [{file,ideIndex:1,readonly:false}];
    },
    async run(api) {
        let pid=await api.launch('brokerqa','redirect');
        for (const name of names) await api.check(name,async()=>{
            const marker='REDIRECT '+name.toUpperCase()+' PASS';
            if (name==='failure') {
                pid=await api.launch('brokerqa','redirect-failure');
                await api.until(()=>api.guestLog().split('REDIRECT FLUSH READY')[1]?.includes('EXT2 COMMIT ARM'),'redirect commit',60000);
                await api.command('disktest 2 0',1);
            }
            await api.until(()=>api.guestLog().includes(marker),marker,(name==='lines'||name==='grouping')?90000:30000);
            if (name==='lines') {
                const log=api.guestLog().split('REDIRECT ORDER PASS').pop();
                const stats=[...log.matchAll(/TAIL READ (\d+) QUEUE (\d+)/g)];
                const reads=stats.map(m=>Number(m[1])).filter(Boolean);
                const peak=Math.max(...stats.map(m=>Number(m[2])));
                assert.deepEqual(reads,[65536+2]);
                assert(peak>3*1024*1024 && peak<=4*1024*1024);
                fs.writeFileSync(path.join(process.argv[2],'tail-measurements.json'),
                    JSON.stringify({fileBytes:14*1024*1024,readBytes:reads[0],peakQueueBytes:peak}));
            }
            if (name==='feedback') {
                await api.gone(pid);
                const log=api.guestLog().split('REDIRECT ORDER PASS').pop();
                const samples=[...log.matchAll(/GCMD OUTPUT CALLS (\d+)[\s\S]*?elapsed_us=(\d+)/g)];
                assert.equal(samples.length,8);
                const rows=samples.map(([,calls,us],i)=>[i<4?'direct':'buffered',['ps','wc','grep','cat'][i%4],+calls,+us]);
                for(const row of rows.slice(4)) assert.equal(row[2],1);
                fs.writeFileSync(path.join(process.argv[2],'redirect-measurements.csv'),
                    'mode,command,output_calls,elapsed_us\n'+rows.map(r=>r.join(',')).join('\n')+'\n');
            }
            if (name==='failure') {
                await api.gone(pid);
                await api.command('disktest 0 0');
            }
        });
    }
});
