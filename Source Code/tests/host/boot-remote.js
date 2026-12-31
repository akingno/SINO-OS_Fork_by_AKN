'use strict';
const crypto=require('node:crypto');
const assert=require('node:assert/strict'),net=require('node:net'),fs=require('node:fs'),path=require('node:path');
const {Link,Decoder,frame,crc,limit,T}=require('../../tools/hardware/link');
const {create,fixtureSerial}=require('./boot-hp');
exports.names=['codec','read-only','commands','files','faults','install','cancel-install','versions','install-errors'];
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
                await fn(link,{log,q,execute,screen,until,type});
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
        'install-errors':async()=>{
            const name='failed-install',dir=path.join(context.root,'error-app');
            fs.mkdirSync(dir);
            fs.copyFileSync(path.join(__dirname,'../../apps/hello.cpp'),path.join(dir,name+'.cpp'));
            const app=require('../../tools/hardware/deploy').artifact(require('../../tools/build-xqtb').build(name,{
                dir,out:path.join(dir,'out'),sdk:path.join(dir,'../../sdk'),requires:['streams']}));
            const id=()=>crypto.randomBytes(16).toString('hex');
            await target('no-space',true,async l=>{
                const r=(await l.request('capabilities','')).r;
                assert.equal(r.maximum,0);
                await assert.rejects(l.request('install',id(),app),/capacity/);
                assert.equal((await l.request('command','cat origin')).stdout.toString(),'persisted\n');
            },undefined,{prepare(folder){create(folder,'install-full');}});
            await target('catalog-conflict',true,async(l,{q,screen,until})=>{
                const key=data=>q.call('send-key',{keys:['ctrl',data].map(data=>({type:'qcode',data})),'hold-time':20});
                async function approve(input,expected) {
                    const token=id();
                    const result=l.request('install',token,input).catch(error=>error);
                    await until(async()=>l.record.awaitingLocal || !l.active,'pending approval');
                    if(!l.active) throw await result;
                    await key('g');
                    await until(async()=>(await screen()).includes('Ctrl+Y approve'),'confirmation');
                    await new Promise(resolve=>setTimeout(resolve,60));
                    await key('y');
                    assert.match((await result).message,expected);
                    await assert.rejects(l.request('inspect',token),expected);
                    assert.equal((await l.request('versions',name)).r.versions.length,0);
                    assert((await l.request('command','/installed/'+name+'.xqtb')).r.exit);
                }
                const bad=fs.readFileSync(app.file);
                bad[0]=0;
                const file=path.join(dir,'bad.bin');
                fs.writeFileSync(file,bad);
                await approve({file,item:{...app.item,sha256:crypto.createHash('sha256').update(bad).digest('hex')}},/status -1$/);
                // Competing ordinary file between boot and the first catalog commit.
                assert.equal((await l.request('command','echo foreign > /home/.pavonis-state')).r.exit,0);
                await approve(app,/status -11$/);
                assert.equal((await l.request('command','cat /home/.pavonis-state')).stdout.toString(),'foreign\n');
            });
        },
        versions:async()=>{
            const name='versioned',entry='/installed/'+name+'.xqtb',dir=context.root;
            const id=()=>crypto.randomBytes(16).toString('hex');
            const build=n=>{
                const input=path.join(dir,'versions-'+n);
                fs.mkdirSync(input);
                const source=fs.readFileSync(path.join(__dirname,'../../apps/hello.cpp'),'utf8')
                    .replace('int main()', 'int main(int argc,char** argv,char**)')
                    .replace('Hello, Pavonis!','verified-v'+n)
                    .replace('return StreamWriteAll','if(argc && streq(argv[argc-1],"hold")) { for(;;) { Yield(1); } } return StreamWriteAll');
                fs.writeFileSync(path.join(input,name+'.cpp'),source);
                const start=Date.now();
                const app=require('../../tools/hardware/deploy').artifact(require('../../tools/build-xqtb').build(name,{
                    dir:input,out:path.join(input,'out'),sdk:path.join(dir,'../sdk'),requires:['streams']}));
                report.lifecycle.push({build:app.item.buildId,ms:Date.now()-start});
                return app;
            };
            report.lifecycle=[];
            const a=build(1),b=build(2),initial=id(),removed=id();
            function session(l,{q,until,screen}) {
                const key=data=>q.call('send-key',{keys:['ctrl',data].map(data=>({type:'qcode',data})),'hold-time':20});
                return {key,list:async()=> (await l.request('versions',name)).r,
                    async change(op,item,token=id()) {
                        const result=l.request(op,token,item).catch(error=>({error}));
                        await until(async()=>l.record.awaitingLocal || !l.active,'local review pending');
                        if(!l.active) throw (await result).error||Error('missing confirmation');
                        await key('g');
                        await until(async()=>(await screen()).includes('Ctrl+Y approve'),'review screen');
                        await new Promise(resolve=>setTimeout(resolve,60));
                        await key('y');
                        const answer=await result;
                        if(answer.error) throw answer.error;
                        report.lifecycle.push(answer.r);
                        return answer.r;
                    },
                    async run(n) {
                        const x=await l.request('command',entry);
                        assert.equal(x.r.exit,0);assert.equal(x.stdout.toString(),'verified-v'+n+'\n');
                        report.lifecycle.push({run:n,ms:x.r.ms});
                    }
                };
            }
            const reuse=from=>({prepare(folder){fs.copyFileSync(path.join(dir,from,'private.qcow2'),path.join(folder,'private.qcow2'));}});
            await target('versions',true,async(l,ctx)=>{
                const {list,run,change,key}=session(l,ctx);
                const start=await change('install',a,initial);
                await run(1);
                assert((await l.request('command','echo blocked > /home/.pavonis-state')).r.exit);
                assert((await l.request('command','rm /home/.pavonis-'+initial)).r.exit);
                await ctx.type(entry+' hold');
                const old=(await list()).instances[0];
                assert.equal(old.revision,1);
                await assert.rejects(l.request('install',id(),b),/status -11/);
                const candidate=await change('install',{...b,candidate:true,expected:1});
                assert.equal(candidate.state,'committed');
                assert.equal((await list()).selected,1);
                await run(1);
                await change('select',{name,expected:2,target:2});
                await run(2);
                assert.deepEqual((await list()).instances,[old]);
                await change('select',{name,expected:3,target:1});
                await run(1);
                await change('select',{name,expected:4,target:2});
                const state=await list();
                assert.equal(state.boot,start.boot);assert.equal(state.build,start.build);
                assert.equal(state.generation,5);assert.equal(state.selected,2);
                await key('c');
                await ctx.until(async()=>!(await list()).instances.length,'old PID cleanup');
            });
            await target('resume',true,async(l,ctx)=>{
                const {list,run,change,key}=session(l,ctx);
                const state=await list();
                assert.equal(state.selected,2);assert.equal(state.versions.length,2);
                assert.equal((await l.request('inspect',initial)).r.sha256,a.item.sha256);
                await run(2);
                await change('select',{name,expected:5,target:1});
                await run(1);
                await ctx.type(entry+' hold');
                const old=(await list()).instances[0];
                assert.equal(old.revision,1);
                await change('uninstall',{name,expected:6},removed);
                const after=await list();
                assert.equal(after.versions.length,0);
                assert((await l.request('command','ls /home/.pavonis-'+initial)).r.exit);
                assert.deepEqual(after.instances,[old]);
                assert((await l.request('command',entry)).r.exit);
                await key('c');
                await ctx.until(async()=>!(await list()).instances.length,'removed PID cleanup');
            },undefined,reuse('versions'));
            await target('retired',true,async(l,ctx)=>{
                const state=await session(l,ctx).list();
                assert.equal(state.generation,7);assert.equal(state.versions.length,0);
                assert.equal((await l.request('inspect',removed)).r.state,'removed');
                assert((await l.request('command',entry)).r.exit);
                assert.equal((await l.request('command','cat origin')).stdout.toString(),'persisted\n');
            },undefined,reuse('resume'));
            await target('corrupt-catalog',true,async l=>{
                assert.equal((await l.request('capabilities','')).r.maximum,0);
                assert((await l.request('command',entry)).r.exit);
                assert.equal((await l.request('command','cat origin')).stdout.toString(),'persisted\n');
            },undefined,{prepare(folder){
                reuse('versions').prepare(folder);
                const file=path.join(folder,'private.qcow2');
                // The private uncompressed fixture has a single current catalog
                // plus possible superseded copies. Damage every matching tag input.
                const raw=fs.readFileSync(file),magic=Buffer.from('5650433101000000b400000000000000','hex');
                let count=0;
                for(let off=raw.indexOf(magic);off!==-1;off=raw.indexOf(magic,off+16)){
                    raw[off+16]^=1;count++;
                }
                assert(count>0);fs.writeFileSync(file,raw);
            }});
        },
        install:()=>target('install',true,async(l,{q,screen,until,type,log})=>{
            const {artifact}=require('../../tools/hardware/deploy');
            const dir=context.root;
            fs.copyFileSync(path.join(__dirname,'../../apps/hello.cpp'),path.join(dir,'hello-dev.cpp'));
            const app=artifact(require('../../tools/build-xqtb').build('hello-dev',{
                dir,out:path.join(dir,'apps'),sdk:path.join(dir,'../sdk'),requires:['streams']}));
            const cap=(await l.request('capabilities','')).r;
            assert(cap.maximum>limit && cap.features.includes('streams'));
            const id=()=>crypto.randomBytes(16).toString('hex');
            const op=id();
            const change=item=>({...app,item:{...app.item,...item}});
            await assert.rejects(l.request('install',id(),change({requires:['missing']})),/missing features/);
            const key=data=>q.call('send-key',{keys:['ctrl',data].map(data=>({type:'qcode',data})),'hold-time':20});
            async function openReview(){
                await key('g');
                await until(async()=>{const s=await screen();return s.includes('LOCAL INSTALL') &&
                    s.includes('hello-dev') && s.includes(app.item.sha256.slice(32));},'physical confirmation');
                await new Promise(resolve=>setTimeout(resolve,80));
            }
            async function decide(operation,approve){
                const offset=log().length;
                await type('sleep 60');
                await until(async()=>log().slice(offset).includes('start gcmd.xqtb'),'foreground sleep');
                const outcome=l.request('install',operation,app).catch(error=>({error}));
                await until(async()=>l.record.awaitingLocal || !l.active,'waiting for install');
                if(!l.active) throw (await outcome).error||Error('no review');
                if(approve) await openReview();
                else assert(!(await screen()).includes('LOCAL INSTALL'));
                await key('c');
                await until(async()=>{const s=await screen();return s.includes('canceled') &&
                    s.trimEnd().endsWith('pvsh:~ $');},'Ctrl+C returns foreground to shell');
                assert(l.active,'Ctrl+C must leave installation pending');
                await openReview();
                if(approve){
                    await key('g'); // repeated review shortcut is not a decision
                    await new Promise(resolve=>setTimeout(resolve,100));
                    assert(l.active && (await screen()).includes('LOCAL INSTALL'));
                    await key('y');
                }else{
                    await q.call('send-key',{keys:[{type:'qcode',data:'esc'}],'hold-time':20});
                }
                const answer=await outcome;
                if(answer.error) throw answer.error;
                return answer.r;
            }
            const denied=id();
            await assert.rejects(decide(denied,false),/status -3/);
            await assert.rejects(l.request('inspect',denied),/status -3/);
            await assert.rejects(l.request('install',denied,app),/status -3/);
            const write=l.write;
            let duplicated=false;
            l.write=b=>{write(b);if(!duplicated && b[2]===T.data){duplicated=true;write(b);}};
            const read=l.read.bind(l);
            l.read=async end=>{
                const p=await read(end);
                if(p.type===T.state && p.body.readUInt32LE(4)===3) throw Error('lost final reply');
                return p;
            };
            await assert.rejects(decide(op,true),/lost final reply/);
            assert(duplicated && l.record.unknown);
            l.write=write;l.read=read;
            const status=(await l.request('inspect',op)).r;
            assert.equal(status.state,'active');assert.equal(status.sha256,app.item.sha256);
            assert.equal((await l.request('install',op,app)).r.selection,1);
            await assert.rejects(l.request('install',op,change({buildId:'a'.repeat(64)})),/status -11/);
            const run=await l.request('command','/installed/hello-dev.xqtb');
            assert.equal(run.stdout.toString(),'Hello, Pavonis!\n');assert.equal(run.r.exit,0);
            await assert.rejects(l.request('put','/installed/hello-dev.xqtb',Buffer.from('x'),true),/status -3/);
        }),
        'cancel-install':()=>target('cancel-install',true,async (l,{execute})=>{
            const file=path.join(context.root,'large.bin'),data=Buffer.alloc(limit+1,65);
            fs.writeFileSync(file,data);
            const app={file,item:{name:'cancel',abi:2,bytes:data.length,requires:[],sha256:crypto.createHash('sha256').update(data).digest('hex'),
                buildId:'b'.repeat(64),sdkSha256:'c'.repeat(64)}};
            const op=crypto.randomBytes(16).toString('hex'),write=l.write;
            await assert.rejects(l.request('install',op,app),/status -15/);
            app.item.abi=1;
            l.write=b=>{if(b[2]===T.fin)l.abort('disconnect');else write(b);};
            await Promise.all([assert.rejects(l.request('install',op,app),/disconnect/),execute('ps','RESIDENT_KIB')]);
            l.write=write;
            await assert.rejects(l.request('inspect',op),/status -27/);
            assert.equal(l.record.state,'rejected');
            assert.equal(l.record.bytes,data.length);
            assert((await l.request('command','/installed/cancel.xqtb')).r.exit);
        }),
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
