'use strict';
const assert=require('node:assert/strict'),crypto=require('node:crypto');
const T={hello:1,ready:2,log:3,command:4,out:5,err:6,done:7,put:8,get:9,ack:10,data:11,fin:12,result:13,cancel:14,reject:15,busy:16,path:17,info:18,install:19,inspect:20,state:21,local:22,catalog:23,instance:24};
const limit=1048576,volume='36801d74b8454b93a92f39c96308216a';
function crc(bytes,prior=0){
    let v=~prior;
    for(const b of bytes){v^=b;for(let i=0;i<8;i++)v=(v>>>1)^((v&1)?0xedb88320:0);}
    return (~v)>>>0;
}
function number(n){const b=Buffer.alloc(8);b.writeBigUInt64LE(BigInt(n));return b;}
function frame(type,session,id,seq=0,body=Buffer.alloc(0),flags=0){
    assert(body.length<=1024);
    const b=Buffer.alloc(26+body.length);
    b[0]=1;b[1]=type;b.writeUInt16LE(flags,2);session.copy(b,4);
    b.writeUInt32LE(id,12);b.writeUInt32LE(seq,16);b.writeUInt16LE(body.length,20);body.copy(b,22);
    b.writeUInt32LE(crc(b.subarray(0,-4)),b.length-4);
    const out=[126];
    for(const c of b)if(c===125||c===126)out.push(125,c^32);else out.push(c);
    out.push(126);return Buffer.from(out);
}
// Outside a frame retain boot text. A delimiter followed by version 1
// starts a binary region. Never reinterpret invalid binary as console text.
class Decoder{
    constructor(packet,text,bad=()=>{}){Object.assign(this,{packet,text,bad,buf:[],armed:false});}
    push(chunk,now=performance.now()){
        if(!chunk.length)return;
        // A reboot can leave the final frame unterminated.
        if(now-this.lastByte>1000 && (this.binary || this.armed)){
            if(this.binary)this.bad();
            this.binary=this.armed=this.invalid=this.escape=false;
            this.buf=[];
        }
        this.lastByte=now;
        let plain=[];
        const flush=()=>{if(plain.length)this.text(Buffer.from(plain));plain=[];};
        for(let c of chunk){
            if(c===126){
                flush();
                if(this.binary){
                    const b=Buffer.from(this.buf);
                    if(!this.invalid&&!this.escape&&b.length>=26&&b.length===26+b.readUInt16LE(20)&&
                        b.readUInt32LE(b.length-4)===crc(b.subarray(0,-4)))
                        this.packet({type:b[1],flags:b.readUInt16LE(2),session:b.subarray(4,12),id:b.readUInt32LE(12),
                            seq:b.readUInt32LE(16),body:b.subarray(22,-4)});
                    else this.bad();
                }
                this.armed=true;this.binary=this.escape=this.invalid=false;this.buf=[];
            }else if(this.binary){
                if(this.escape){if(c!==94&&c!==93)this.invalid=true;c^=32;this.escape=false;}
                else if(c===125){this.escape=true;continue;}
                if(this.buf.length<1050)this.buf.push(c);else this.invalid=true;
            }else{
                if(this.armed && c===1){this.binary=true;this.buf=[1];}
                else plain.push(c);
                this.armed=false;
            }
        }
        flush();
    }
}

class Link {
    constructor(build,write,text=()=>{},trace=()=>{}){
        Object.assign(this,{build,write,trace,queue:[],generation:0});
        let tail='';
        this.decoder=new Decoder(p=>{
            trace('rx',p);
            if(p.type===T.log && !p.id){text(p.body);return;}
            if(!this.active || !p.session.equals(this.session) || p.id!==this.id)return;
            if(this.queue.length>=64)return this.abort('reply overflow');
            this.queue.push(p);this.wake?.();
        },b=>{
            text(b);tail+=b.toString('latin1');
            if(/!(?:PAVONIS|SINO) EMERGENCY|LDR ENTER|KERNEL ENTER/.test(tail)){
                if(tail.includes('LDR ENTER'))this.generation++;
                this.abort('target reboot or emergency');tail='';
            }
            tail=tail.slice(-32);
        },()=>trace('corrupt',{}));
    }
    abort(message){this.error=message;this.wake?.();}
    send(type,seq,body,flags){
        this.trace('tx',{type,seq,id:this.id,body,session:this.session,flags});
        this.write(frame(type,this.session,this.id,seq,body,flags));
    }
    async read(end){
        const delay=Math.min(end,this.deadline)-Date.now();
        if(delay<=0)throw Error('timeout');
        if(!this.error&&!this.queue.length)await new Promise(resolve=>{
            const timer=setTimeout(resolve,delay);
            this.wake=()=>{clearTimeout(timer);resolve();};
        });
        this.wake=null;
        if(this.error)throw Error(this.error);
        const p=this.queue.shift();
        if(!p)throw Error('timeout');
        if(p.type===T.reject || p.type===T.busy)throw Error('rejected or busy');
        if(p.type===T.result){
            assert.equal(p.body.length,20);
            Object.assign(this.record,{status:p.body.readInt32LE(),bytes:Number(p.body.readBigUInt64LE(4)),
                crc:p.body.readUInt32LE(12),publication:p.body.readUInt32LE(16)});
            if(this.record.status)throw Error('file status '+this.record.status+' offset '+this.record.bytes);
        }
        return p;
    }
    async request(op,arg,bytes,replace=false){
        if(this.active)throw Error('collector busy');
        this.active=true;this.id=0;this.queue=[];this.error=null;
        const streams=[[],[]];
        const start=Date.now();
        this.deadline=start+(op==='command'?40000:600000);
        this.session=crypto.randomBytes(8);
        const r=this.record={op,arg,session:this.session.toString('hex'),generation:this.generation,build:this.build,retries:0};
        try {
            this.send(T.hello,0);
            let p=await this.read(start+5000);
            assert(p.type===T.ready && !p.seq && p.body.length>5,'missing HELLO');
            const [id,vol,tail]=p.body.subarray(0,-4).toString().split('\0');
            assert.equal(id,this.build);assert.equal(tail,'');assert.equal(p.body.readUInt32LE(p.body.length-4),limit);
            assert((vol===volume&&p.flags===7)||(vol==='readonly'&&p.flags===3),'unexpected volume');
            r.volume=vol;
            if(op==='put'&&vol!==volume)throw Error('read-only workspace');
            this.id=r.id=1;
            if(['capabilities','inspect','install','versions','select','uninstall'].includes(op)) return await require('./deploy').deploy(this,T,crc,op,arg,bytes);
            if(op==='command'){
                const command=Buffer.from(arg);
                assert(command.length>0&&command.length<=1023&&!/[\0\r\n]/.test(arg));
                this.send(T.command,0,command);
                for(let seq=0;;seq++){
                    p=await this.read(this.deadline);
                    assert.equal(p.seq,seq,'output sequence');
                    if(p.type===T.done)break;
                    assert(p.type===T.out||p.type===T.err);
                    streams[p.type-T.out].push(p.body);
                }
                assert.equal(p.body.length,20);
                const [stdout,stderr]=streams.map(a=>Buffer.concat(a));
                Object.assign(r,{status:p.body.readInt32LE(),reason:p.body.readUInt32LE(4),exit:p.body.readInt32LE(8),
                    truncated:p.flags,out:p.body.readUInt32LE(12),err:p.body.readUInt32LE(16)});
                assert.equal(stdout.length,Math.min(r.out,65536));assert.equal(stderr.length,Math.min(r.err,65536));
                if(r.status || r.reason!==1)throw Error('command failed '+JSON.stringify(r));
                return {stdout,stderr,r};
            }
            const put=op==='put',path=Buffer.from(arg);
            assert(put||op==='get');assert(path.length&&path.length<4096&&!arg.includes('\0'));
            if(put)assert(bytes.length<=limit);
            const head=Buffer.alloc(10);
            if(put)head.writeUInt32LE(bytes.length);
            head.writeUInt16LE(path.length,8);
            let seq=0;
            const exchange=async(type,b,flags=0)=>{
                for(let attempt=0;;attempt++){
                    this.send(type,seq,b,flags);
                    const end=Date.now()+(type===T.data||type===T.path?2000:15000);
                    try{
                        do {p=await this.read(end);} while(p.type===T.ack&&p.seq<seq);
                        assert(p.type===T.ack && p.seq===seq && p.body.length===8,'expected ACK');
                        return Number(p.body.readBigUInt64LE());
                    }catch(e){
                        if(e.message!=='timeout'||attempt>=3||![T.data,T.path].includes(type))throw e;
                        r.retries++;
                    }
                }
            };
            let size=await exchange(put?T.put:T.get,Buffer.concat([head,path.subarray(0,1014)]),+replace);
            for(let i=1014;i<path.length;i+=1024){
                assert.equal(size,i);seq++;size=await exchange(T.path,path.subarray(i,i+1024));
            }
            if(put){
                assert.equal(size,0);
                for(let i=0;i<bytes.length;i+=1016){
                    const part=bytes.subarray(i,i+1016);seq++;
                    assert.equal(await exchange(T.data,Buffer.concat([number(i),part])),i+part.length);
                }
                const fin=Buffer.alloc(12);fin.writeUInt32LE(bytes.length);fin.writeUInt32LE(crc(bytes),8);
                r.finSent=true;this.send(T.fin,++seq,fin);
            }else{
                assert(size<=limit);
                bytes=Buffer.alloc(size);
                let offset=0,prev;
                while(offset<size){
                    const end=Date.now()+15000;
                    do{
                        p=await this.read(end);
                        assert(p.type===T.data&&p.body.length>8);
                        if(p.seq!==seq)break;
                        assert(prev?.equals(p.body));this.send(T.ack,seq,number(offset));
                    }while(true);
                    assert.equal(p.seq,++seq);
                    assert.equal(Number(p.body.readBigUInt64LE()),offset);
                    assert(offset+p.body.length-8<=size);
                    prev=p.body;offset+=p.body.copy(bytes,offset,8);
                    this.send(T.ack,seq,number(offset));
                }
                p=await this.read(Date.now()+15000);
                assert(p.type===T.fin&&p.seq===++seq&&p.body.length===12);
                assert.equal(Number(p.body.readBigUInt64LE()),size);assert.equal(p.body.readUInt32LE(8),crc(bytes));
            }
            p=await this.read(Date.now()+30000);
            assert(p.type===T.result&&p.seq===seq);
            assert.equal(r.bytes,bytes.length);assert.equal(r.crc,crc(bytes));assert.equal(r.publication,put?2:0);
            r.sha256=crypto.createHash('sha256').update(bytes).digest('hex');
            return {bytes,r};
        }catch(e){
            if(this.id && !this.error && !r.finSent && r.status===undefined){
                try{this.send(T.cancel,0);}catch{}
            }
            if(op==='command'){
                const [stdout,stderr]=streams.map(a=>Buffer.concat(a));
                e.partial={stdout,stderr};
            }
            r.error=e.message;r.unknown??=!!this.id && r.status===undefined;
            throw e;
        }finally{
            r.ms=Date.now()-start;r.bytesPerSecond=r.bytes?Math.round(1000*r.bytes/Math.max(1,r.ms)):0;
            this.active=false;
        }
    }
}
module.exports={T,Link,Decoder,frame,crc,limit,volume};
