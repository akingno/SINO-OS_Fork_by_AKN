'use strict';
const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const crypto=require('node:crypto');
const features=['streams','files-v2','terminal','threads'];
const states=['unknown','receiving','pending','active','rejected','unconfirmed','committed','removed'];
const hash=data=>crypto.createHash('sha256').update(data).digest('hex');
function artifact(dir) {
    const manifest=JSON.parse(fs.readFileSync(path.join(dir,'manifest.json'),'utf8'));
    assert.equal(manifest.files.length,1,'expected a single application build');
    const item=manifest.files[0],{buildId,...inputs}=item;
    assert.equal(buildId,hash(JSON.stringify(inputs)),'manifest build identity mismatch');
    assert(/^[a-z][a-z0-9_-]{0,25}$/.test(item.name) && item.name===manifest.selection,'invalid application name');
    assert(item.architecture==='i386' && item.format==='ELF32' && item.abi===1,'unsupported architecture, format or Note');
    for(const id of [item.sha256,item.sdkSha256]) assert(/^[0-9a-f]{64}$/.test(id));
    assert(Number.isSafeInteger(item.bytes)&&item.bytes>0);
    return {item,file:path.join(dir,item.name+'.xqtb')};
}
function operation(id) {
    assert(/^[a-f0-9]{32}$/.test(id)&&!/^0+$/.test(id),'expected 32 lower-case hex digits for operation ID');
    return Buffer.from(id,'hex');
}
async function versions(link,T,name) {
    assert(/^[a-z][a-z0-9_-]{0,25}$/.test(name),'invalid name');
    const state={name,generation:0,selected:0,versions:[],instances:[]};
    const ids=new Map();
    async function read(type,cursor) {
        const q=Buffer.alloc(4);q.writeUInt32LE(cursor);
        link.id++;link.record.id=link.id;
        link.send(type,0,q);
        const p=await link.read(Date.now()+10000);
        assert(p.type===type && !p.seq && !p.flags,'catalog unavailable');
        return p.body;
    }
    for(let i=1;;i++){
        const row=await read(T.catalog,i);
        if(!row.length) break;
        assert.equal(row.length,192);assert.equal(row.readUInt32LE(),i);
        const m=row.subarray(12);
        if(m.toString('ascii',48,76).split('\0')[0]!==name) continue;
        const revision=m.readUInt32LE(44)+1;
        state.generation=revision;
        if(m.readUInt32LE(172)>2) continue;
        ids.set(i,revision);
        const selected=!!row.readUInt32LE(4);
        if(selected) state.selected=revision;
        if(!row.readUInt32LE(8)) state.versions.push({revision,selected,bytes:m.readUInt32LE(24),
            sha256:m.toString('hex',76,108),buildId:m.toString('hex',108,140),sdkSha256:m.toString('hex',140,172),
            requires:features.filter((_,j)=>m.readUInt32LE(28)&(1<<j))});
    }
    for(let cursor=0;;) {
        const item=await read(T.instance,cursor);
        if(!item.length) break;
        assert(item.length===12 && item.readUInt32LE()>cursor);
        cursor=item.readUInt32LE();
        const revision=ids.get(item.readUInt32LE(8));
        if(revision) state.instances.push({pid:item.readUInt32LE(4),revision});
    }
    return state;
}
async function deploy(link,T,crc,op,arg,input) {
    const r=link.record;
    link.send(T.info,0);
    const hello=await link.read(Date.now()+10000).catch(e=>{
        throw Error('target does not confirm deployment protocol v2: '+e.message);
    });
    const b=hello.body;
    assert(hello.type===T.info && !hello.seq && !hello.flags && b.length===32);
    assert(b.readUInt32LE(20)===2 && b.readUInt32LE(24)===3 && b.readUInt32LE(28)===1,'incompatible deployment protocol');
    const block=b.readUInt32LE(12),mask=b.readUInt32LE(16);
    assert(block>0 && block<=1016);
    Object.assign(r,{boot:b.subarray(0,8).toString('hex'),maximum:b.readUInt32LE(8),block,
        features:features.filter((_,i)=>mask&(1<<i)),protocol:2,architecture:'i386',format:'ELF32',abi:1});
    if(op==='capabilities') return {r};
    if(op==='versions') {
        Object.assign(r,await versions(link,T,arg));
        return {r};
    }
    const id=operation(arg);
    r.operation=arg;
    link.id=r.id=2;
    let descriptor;
    function finish(p) {
        assert(p.type===T.state && !p.flags && !p.seq && [16,196].includes(p.body.length),'expected installation receipt');
        const data=p.body,phase=data.readUInt32LE(4);
        assert(phase<states.length);
        if(data.length===196) {
            if(descriptor) assert(data.subarray(16).equals(descriptor),'different installation receipt');
            assert(data.subarray(24,40).equals(id));
            r.receiptBoot=data.toString('hex',16,24);
            r.action=data.readUInt32LE(188);
            r.target=data.readUInt32LE(192);
            Object.assign(r,{name:data.toString('ascii',64,92).split('\0')[0],sha256:data.toString('hex',92,124),
                applicationBuild:data.toString('hex',124,156),sdkSha256:data.toString('hex',156,188)});
        }
        Object.assign(r,{status:data.readInt32LE(),state:states[phase],bytes:data.readUInt32LE(8),
            generation:data.readUInt32LE(12),unknown:phase===5||phase===0});
        if(r.status) throw Error('installation '+r.state+' status '+r.status);
        assert(data.length===196 && [3,6,7].includes(phase) && r.generation===data.readUInt32LE(60)+1);
        if(r.action<=2) assert.equal(r.bytes,data.readUInt32LE(40));
        if(phase===3) r.selection=r.target||r.generation;
        return {r};
    }
    if(op==='inspect') {
        link.send(T.inspect,0,id);
        return finish(await link.read(Date.now()+10000));
    }
    const {expected=0,target=0,name,file}=input;
    const action=op==='select'?3:op==='uninstall'?4:input.candidate?2:1;
    let item=input.item;
    if(action>2) {
        const state=await versions(link,T,name);
        assert.equal(state.generation,expected,'stale application generation');
        assert(state.versions.length,'nothing installed');
        const source=action===3?state.versions.find(v=>v.revision===target)
            :state.versions.find(v=>v.selected)||state.versions[0];
        assert(source,'version not available');
        item={...source,name,abi:1};
        r.id=++link.id;
    }
    assert.equal(r.volume,'36801d74b8454b93a92f39c96308216a','read-only workspace');
    assert(action>2 || item.bytes<=r.maximum,'application exceeds target capacity '+r.maximum);
    const missing=item.requires.filter(f=>!r.features.includes(f));
    assert(!missing.length,'missing features: '+missing.join(', '));
    descriptor=Buffer.alloc(180);
    descriptor.writeUInt32LE(expected,44);
    descriptor.writeUInt32LE(action,172);descriptor.writeUInt32LE(target,176);
    b.copy(descriptor,0,0,8);id.copy(descriptor,8);
    descriptor.writeUInt32LE(item.bytes,24);
    descriptor.writeUInt32LE(item.requires.reduce((a,f)=>a|(1<<features.indexOf(f)),0),28);
    descriptor.writeUInt32LE(2,32);descriptor.writeUInt32LE(3,36);descriptor.writeUInt32LE(item.abi,40);
    descriptor.write(item.name,48,'ascii');
    descriptor.write(item.sha256,76,'hex');descriptor.write(item.buildId,108,'hex');descriptor.write(item.sdkSha256,140,'hex');
    async function review(p) {
        if(p.type===T.state) return finish(p);
        assert(p.type===T.local && p.body.equals(id),'expected local decision');
        r.awaitingLocal=true;
        link.trace('local',p);
        const start=Date.now();
        const result=finish(await link.read(Date.now()+200000+Math.ceil(item.bytes/65536)*1000));
        r.reviewAndCommitMs=Date.now()-start;
        return result;
    }
    if(action>2) {
        link.send(T.install,0,descriptor);
        return review(await link.read(Date.now()+15000));
    }
    const fd=fs.openSync(file,'r');
    try {
        const st=fs.fstatSync(fd);
        assert(st.isFile() && st.size===item.bytes,'application size mismatch');
        // Conservative overall bound at 115200 8N1. Per-block deadlines
        // detect stalls independently of the negotiated application size.
        link.deadline=Date.now()+240000+Math.ceil(item.bytes/2048)*1000;
        link.send(T.install,0,descriptor);
        let p=await link.read(Date.now()+15000);
        if(p.type===T.state) return finish(p);
        assert(p.type===T.ack && !p.flags && !p.seq && p.body.length===8 && p.body.readBigUInt64LE()===0n);
        const transferStart=Date.now();
        let seq=0,sum=0;
        r.retriedBytes=0;
        const digest=crypto.createHash('sha256'),buf=Buffer.alloc(block+8);
        for(let offset=0;offset<st.size;) {
            const n=Math.min(block,st.size-offset);
            assert.equal(fs.readSync(fd,buf,8,n,offset),n,'short application read');
            buf.writeBigUInt64LE(BigInt(offset));
            const body=buf.subarray(0,n+8);
            digest.update(body.subarray(8));sum=crc(body.subarray(8),sum);
            ++seq;
            for(let attempt=0;;attempt++){
                link.send(T.data,seq,body);
                const end=Date.now()+2500;
                try {
                    do { p=await link.read(end); } while(p.type===T.ack && p.seq<seq);
                    if(p.type===T.state) return finish(p);
                    assert(p.type===T.ack && p.seq===seq && !p.flags && p.body.length===8 &&
                           p.body.readBigUInt64LE()===BigInt(offset+n),'unexpected deployment offset');
                    break;
                } catch(e) {
                    if(e.message!=='timeout'||attempt>=3) throw e;
                    r.retries++;r.retriedBytes+=n;
                }
            }
            offset+=n;
        }
        assert.equal(digest.digest('hex'),item.sha256,'artifact changed');
        r.transferMs=Date.now()-transferStart;
        const fin=Buffer.alloc(12);fin.writeUInt32LE(item.bytes);fin.writeUInt32LE(sum,8);
        link.send(T.fin,++seq,fin);
        const end=Date.now()+15000;
        do {p=await link.read(end);} while(p.type===T.ack && p.seq<seq);
        return await review(p);
    } finally {fs.closeSync(fd);}
}
module.exports={artifact,deploy};
