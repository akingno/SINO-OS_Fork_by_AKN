/* Pipe-backed CLI sessions over the development-only UART transport. */
const crypto = require('node:crypto');
const assert = require('node:assert/strict');
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
const words = (...values) => {const b=Buffer.alloc(values.length*4);values.forEach((v,i)=>b.writeUInt32LE(v>>>0,i*4));return b;};
class RunSession {
    constructor(channel) {
        this.channel=channel;do {this.nonce=crypto.randomBytes(8);} while(this.nonce.equals(Buffer.alloc(8)));
        this.id=0;this.tokens=new Set();
    }
    async rpc(op, body=Buffer.alloc(0), options={}) {
        if (this.id === 0xffffffff) throw Error('Run request IDs exhausted.');
        const payload=Buffer.concat([words(op),this.nonce,body]);
        const reply=await this.channel.request(++this.id,payload,5000,{magic:'SCS2',...options});
        assert(!reply.overflow && reply.output.length>=8,'invalid run response');
        assert(reply.output.subarray(0,8).equals(this.nonce),'run session mismatch');
        return {status:reply.status,body:reply.output.subarray(8)};
    }
    async hello() {
        const reply=await this.rpc(1);
        assert.equal(reply.status,0,'run handshake');
        assert.equal(reply.body.length,32);assert.equal(reply.body.readUInt32LE(),32);
        assert.equal(reply.body.readUInt32LE(4),2,'live run protocol required');
        this.limits=Array.from({length:8},(_,i)=>reply.body.readUInt32LE(i*4));
        return this.limits;
    }
    static encodeStart(program,args,input,timeoutTicks) {
        assert(typeof program==='string' && program.startsWith('/') && !program.includes('\0'));
        assert(Array.isArray(args) && args.length<=16);
        const path=Buffer.from(program,'utf8');assert(path.length<128);
        const parts=args.map(s=>{assert(typeof s==='string'&&!s.includes('\0'));return Buffer.from(s+'\0','utf8');});
        const bytes=Buffer.concat(parts);assert(bytes.length<=3072);
        input=Buffer.from(input);assert(input.length<=4096);
        assert(Number.isInteger(timeoutTicks)&&timeoutTicks>=0&&timeoutTicks<=60000);
        const head=Buffer.alloc(208);head.writeUInt32LE(timeoutTicks,0);head.writeUInt32LE(args.length,4);
        head.writeUInt32LE(bytes.length,8);head.writeUInt32LE(input.length,12);path.copy(head,16);
        let offset=0;parts.forEach((part,i)=>{head.writeUInt32LE(offset,144+i*4);offset+=part.length;});
        return Buffer.concat([head,bytes,input]);
    }
    async start(program,args=[],input=Buffer.alloc(0),timeoutTicks=500,prepareMs=10000) {
        let body=RunSession.encodeStart(program,args,input,timeoutTicks);
        assert(body.length<=7376,'SCS2 payload capacity launch body');
        let reply;const deadline=Date.now()+prepareMs;
        do {
            reply=await this.rpc(2,body);
            if(reply.status!==-6)break;
            assert(Date.now()<deadline,'asynchronous launch preparation timed out');await sleep(25);
        }while(true);
        if(reply.status!==0){const e=Error('Run launch failed: '+reply.status);e.guestStatus=reply.status;throw e;}
        assert.equal(reply.body.length,4);const token=reply.body.readUInt32LE();assert(token>0);
        this.tokens.add(token);return token;
    }
    async poll(token) {
        const reply=await this.rpc(3,words(token));
        if(reply.status===-6){assert.equal(reply.body.length,0);return null;}
        assert.equal(reply.status,0,'run result');assert.equal(reply.body.length,96);
        const b=reply.body;assert.equal(b.readUInt32LE(),72);assert.equal(b.readUInt32LE(4),2);
        assert(b.readUInt32LE(24)<=2,'known completion detail');
        if(b.readUInt32LE(12)!==2) assert.equal(b.readUInt32LE(28),0,'only faults carry an instruction pointer');
        const result={pid:b.readUInt32LE(8),reason:b.readUInt32LE(12),code:b.readInt32LE(16),vector:b.readUInt32LE(20),detail:b.readUInt32LE(24),faultEip:b.readUInt32LE(28),
            elapsedUs:Number(b.readBigUInt64LE(32)),cpuUs:Number(b.readBigUInt64LE(40)),userUs:Number(b.readBigUInt64LE(48)),systemUs:Number(b.readBigUInt64LE(56)),childrenUs:Number(b.readBigUInt64LE(64)),
            inputBytes:b.readUInt32LE(72),incomplete:!!b.readUInt32LE(76),
            stdoutBytes:Number(b.readBigUInt64LE(80)),stderrBytes:Number(b.readBigUInt64LE(88))};
        return result;
    }
    async pull(token) {
        const {status,body}=await this.rpc(7,words(token));
        assert.equal(status,0,'live pipe read');
        assert(body.length>=8);
        const n=body.readUInt32LE(),m=body.readUInt32LE(4);
        assert(n<=4096 && m<=4096 && body.length===8+n+m,'pipe response lengths');
        return [body.subarray(8,8+n),body.subarray(8+n)];
    }
    async cancel(token) {const r=await this.rpc(4,words(token));assert.equal(r.status,0);}
    async release(token) {const r=await this.rpc(5,words(token));assert.equal(r.status,0);this.tokens.delete(token);}
    async heartbeat() {const r=await this.rpc(6);assert.equal(r.status,0);}
    async collect(token,{hostTimeoutMs=15000,onData}={}) {
        const deadline=Date.now()+hostTimeoutMs, chunks=[[],[]], totals=[0,0];
        let result;
        for (;;) {
            if(Date.now()>deadline){const e=Error('Host timed out without a confirmed guest result.');e.classification='host-timeout';throw e;}
            const pair=await this.pull(token);
            for(let i=0;i<2;i++) {
                if (!pair[i].length) continue;
                totals[i]+=pair[i].length;
                if (onData) onData(i,pair[i]); else chunks[i].push(pair[i]);
            }
            // Empty pipes alone do not imply exit. Conversely the final
            // write may land between an empty pull and a successful poll.
            if (!result && !pair[0].length && !pair[1].length) result=await this.poll(token);
            if (result) {
                assert(totals[0]<=result.stdoutBytes && totals[1]<=result.stderrBytes);
                if (totals[0]===result.stdoutBytes && totals[1]===result.stderrBytes) {
                    return onData ? result : {...result,stdout:Buffer.concat(chunks[0]),stderr:Buffer.concat(chunks[1])};
                }
            } else if (!pair[0].length && !pair[1].length) await sleep(25);
        }
    }
    async run(program,args=[],input=Buffer.alloc(0),{timeoutTicks=500,hostTimeoutMs=timeoutTicks*10+10000,prepareMs,onData}={}) {
        const token=await this.start(program,args,input,timeoutTicks,prepareMs);
        let succeeded=false;
        try {
            const result=await this.collect(token,{hostTimeoutMs,onData});
            succeeded=true;
            return result;
        } finally {
            try {await this.release(token);} catch(error) {if(succeeded)throw error;}
        }
    }
}
module.exports={RunSession,words};
