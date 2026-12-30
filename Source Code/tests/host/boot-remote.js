'use strict';
const assert=require('node:assert/strict'),net=require('node:net'),fs=require('node:fs'),path=require('node:path');
const {Link,Decoder,frame,crc,limit,T}=require('../../tools/hardware/link');
const {create,fixtureSerial}=require('./boot-hp');
exports.names=['codec','read-only','commands','files','faults'];
async function target({run,root,build},label,writable,fn,disk,options={}){
    let socket;
    const dir=path.join(root,label);
    const server=net.createServer(s=>{
        socket=s;s.setNoDelay(true);
        s.on('data',b=>{fs.appendFileSync(path.join(dir,'wire.bin'),b);link.decoder.push(b);});
        s.on('error',err=>link.abort(err.message));
    });
    const link=new Link(build.buildId,b=>socket.write(b),
        b=>fs.appendFileSync(path.join(dir,'serial.bin'),b),
        (direction,p)=>fs.appendFileSync(path.join(dir,'trace'),[direction,p.type,p.id,p.seq,p.body?.length].join(' ')+'\n'));
    await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
    try{
        await run(label,options.kind||'usb',[],writable?'read-write':'read-only',null,disk,{
            buildId:build.buildId,
            endpoint:'tcp:127.0.0.1:'+server.address().port,
            prepare(folder){if(writable)create(folder,'workspace');},
            drives:writable?['-drive','file=private.qcow2,format=qcow2,if=none,id=fixture',
                '-device','ide-hd,drive=fixture,bus=ide.0,model=P3-512,serial='+fixtureSerial]:[],
            ...options,
            async observe({execute,type,log,screen,until,q}){
                await fn(link,{log,q,execute});
                await execute('pwd','/home/user');
                await type('exit');
                await until(async()=>log().includes('HP SAFE TO POWER OFF')&&(await screen()).includes('HP SAFE TO POWER OFF'),'halt');
            }
        });
    }finally{socket?.destroy();server.close();}
}
exports.target=target;
exports.tests=context=>{
    const {report}=context;
    const target=(...args)=>exports.target(context,...args);
    async function round(link,n){
        const bytes=Buffer.alloc(n);
        for(let i=0;i<n;i++)bytes[i]=i;
        if(n>512)bytes.write('\nLDR ENTER\n!PAVONIS EMERGENCY\n',400);
        const file='/home/user/file'+n;
        const put=await link.request('put',file,bytes);
        const get=await link.request('get',file);
        assert(get.bytes.equals(bytes));assert.equal(put.r.sha256,get.r.sha256);
        (report.transfers??=[]).push(put.r,get.r);
    }
    return {
        async codec(){
            const parts=[],errors=[],text=[],s=Buffer.alloc(8,125);
            const decode=new Decoder(p=>parts.push(p),b=>text.push(b),()=>errors.push(1));
            assert.equal(crc(Buffer.from('123456789')),0xcbf43926);
            const data=Buffer.alloc(1024,126),packet=frame(11,s,3,4,data),bad=Buffer.from(packet);
            bad[2]^=1;
            for(const c of Buffer.concat([Buffer.from('boot'),packet,bad,packet.subarray(0,100),frame(1,s,0)]))decode.push([c]);
            assert.equal(parts.length,2);assert.equal(errors.length,2);assert(parts[0].body.equals(data));assert.equal(Buffer.concat(text).toString(),'boot');
            decode.push(packet.subarray(0,100),100);
            decode.push(Buffer.from('LDR ENTER'),1200);
            decode.push(packet,1201);
            assert.equal(errors.length,3);assert.equal(parts.length,3);
            assert.equal(Buffer.concat(text).toString(),'bootLDR ENTER');
            const link=new Link('test',()=>{});
            const ready=Buffer.concat([Buffer.from('test\0readonly\0'),Buffer.alloc(4)]);
            ready.writeUInt32LE(limit,ready.length-4);
            const replies=[{type:T.ready,seq:0,body:ready,flags:3},{type:T.out,seq:0,body:Buffer.from('partial')}];
            link.read=async()=>{if(!replies.length)throw Error('timeout');return replies.shift();};
            await assert.rejects(link.request('command','ps'),e=>e.message==='timeout' &&
                e.partial.stdout.toString()==='partial' && !e.partial.stderr.length && link.record.unknown);
        },
        'read-only':()=>target('ro',false,async l=>{
            assert((await l.request('get','/boot/about.txt')).bytes.length);
            await assert.rejects(l.request('put','/home/user/a',Buffer.alloc(0)),/read-only/);
        }),
        commands:()=>target('cmd',true,async l=>{
            for(const [arg,expected] of [['ps',/pvsh\.xqtb/],['free',/KiB/],['echo alpha | grep alpha',/^alpha\n$/],['cat',/^$/]]){
                const x=await l.request('command',arg);
                assert.equal(x.r.exit,0);assert.match(x.stdout.toString(),expected);assert.equal(x.stderr.length,0);
            }
            assert.equal((await l.request('command','aliases init')).r.exit,0);
            assert.equal((await l.request('command','echo dir=echo changed >config/aliases.conf')).r.exit,0);
            const defaults=await l.request('command','aliases');
            assert.equal(defaults.r.exit,0);
            assert.match(defaults.stdout.toString(),/^dir=ls$/m);
            const fetch=await l.request('command','pavofetch');
            assert.equal(fetch.r.exit,0);
            assert(fetch.stdout.toString().startsWith('OS: PAVONIS '+context.build.version+' x86\n'));
            assert.match(fetch.stdout.toString(),/^OS: PAVONIS .+\nShell: PavoShell\nCPU: .+\nUptime: .+\nMemory: .+ KiB managed\nTerminal: .+\n$/);
            assert(!fetch.stdout.includes(27) && !fetch.stderr.length);
            const fail=await l.request('command','cat missing-hp-file');
            assert(fail.stderr.length&&!fail.stdout.length&&fail.r.exit);
            assert((await l.request('command','cat /boot/pvsh.xqtb')).r.truncated);
            for(const input of ['edit','fg','bg','pavoshell','echo no &']){
                const refused=await l.request('command',input);
                assert.equal(refused.r.exit,2);
                assert.match(refused.stderr.toString(),/Remote shell/);
            }
        }),
        files:()=>target('files',true,async (l,{execute})=>{
            for(const n of [0,1,1016,1017,4096])await round(l,n);
            await assert.rejects(l.request('put','/home/user/file1',Buffer.alloc(1)),/status -10 /);
            await assert.rejects(l.request('get','/boot/../home/user/file1'),/status -1 /);
            await l.request('put','/home/user/file1',Buffer.from('new'),true);
            assert.equal((await l.request('get','/home/user/file1')).bytes.toString(),'new');
            await assert.rejects(l.request('put','/home/user/oversize',Buffer.alloc(limit+1)));
            await Promise.all([round(l,limit),execute('ps','RESIDENT_KIB')]);
        }),
        faults:()=>target('faults',true,async l=>{
            const write=l.write;
            let drop=true;
            l.write=b=>{
                if(b[2]===T.data && drop){drop=false;b=Buffer.from(b);b[5]^=3;}
                write(b);
            };
            await round(l,511);assert(!drop);
            l.write=b=>{if(b[2]===T.fin)l.abort('unplug');else write(b);};
            await assert.rejects(l.request('put','/home/user/abort',Buffer.alloc(40)),/unplug/);
            l.write=write;
            await assert.rejects(l.request('get','/home/user/abort'),/status -4 /);
            assert.equal((await l.request('command','pwd')).stdout.toString(),'/home/user\n');
        })
    };
};
