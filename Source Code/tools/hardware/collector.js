'use strict';
const fs=require('node:fs'),path=require('node:path'),crypto=require('node:crypto');
const {spawn}=require('node:child_process'),{createInterface}=require('node:readline');
const {Link,limit}=require('./link'),{analyze}=require('./capture');
const [dir,port,reconnect]=process.argv.slice(2);
const file=x=>path.join(dir,x),start=Date.now(),meta=JSON.parse(fs.readFileSync(file('manifest.json')));
const channel='PAVONIS-'+crypto.randomUUID();
Object.assign(meta,{port,baud:115200,channel,protocol:1,node:process.version,local:new Date().toString()});
fs.writeFileSync(file('manifest.json'),JSON.stringify(meta,null,2));
let offset=0,connection=0,child,stopped=false;
const log=(name,p)=>fs.appendFileSync(file(name+'.jsonl'),JSON.stringify({ms:Date.now()-start,connection,...p})+'\n');
const event=(kind,bytes=0)=>log('events',{offset,kind,bytes,port,baud:115200});
fs.writeFileSync(file('serial.bin'),'');
const link=new Link(meta.buildId,b=>child.stdin.write(b.toString('base64')+'\n'),b=>{
    fs.appendFileSync(file('serial.bin'),b);event('data',b.length);offset+=b.length;
    process.stdout.write(b.toString('latin1').replace(/[^\x20-\x7e\r\n\t]/g,'?'));
},(direction,{session,id,type,seq,body,flags})=>{
    if(direction==='local') child.stdin.write('?\n');
    log('frames',{direction,session:session?.toString('hex'),id,type,seq,flags,bytes:body?.length});
});
function publish(to,bytes,replace){
    const tmp=path.join(path.dirname(to),'.pavonis-'+crypto.randomUUID());
    const fd=fs.openSync(tmp,'wx');
    try{
        try{fs.writeFileSync(fd,bytes);fs.fsyncSync(fd);}finally{fs.closeSync(fd);}
        if(replace)fs.renameSync(tmp,to);
        else fs.linkSync(tmp,to);
    }finally{if(fs.existsSync(tmp))fs.unlinkSync(tmp);}
}
async function handle(line,current){
    const previous=link.record;
    let result={},q;
    try{
        q=JSON.parse(Buffer.from(line,'base64').toString());
        const {op,arg,local,replace}=q;
        if(!['get','put','command','capabilities','inspect','install','versions','select','uninstall'].includes(op)||typeof arg!=='string')throw Error('invalid request');
        if(['put','get','install'].includes(op) && (!path.isAbsolute(local)||local.startsWith('\\\\')))throw Error('expected local absolute path');
        if(op==='get'&&!replace&&fs.existsSync(local))throw Error('destination exists');
        let data;
        if(op==='install') data={...require('./deploy').artifact(local),expected:q.expected,candidate:q.candidate};
        if(op==='select'||op==='uninstall') data={name:q.name,expected:q.expected,target:q.target};
        if(op==='put'){
            const fd=fs.openSync(local,'r');
            try{
                const a=fs.fstatSync(fd,{bigint:true});
                if(!a.isFile()||a.size>limit)throw Error('expected regular file <= 1 MiB');
                data=Buffer.alloc(Number(a.size));
                const n=fs.readSync(fd,data),b=fs.fstatSync(fd,{bigint:true});
                if(n!==data.length||a.size!==b.size||a.ctimeNs!==b.ctimeNs||a.mtimeNs!==b.mtimeNs)throw Error('source changed');
            }finally{fs.closeSync(fd);}
        }
        const res=await link.request(op,arg,data,!!replace);
        result={...res.r};
        if(op==='get'){publish(local,res.bytes,replace);result.localPublished=true;}
        if(op==='command'){
            for(const key of ['stdout','stderr']){
                fs.writeFileSync(file(result.session+'.'+key),res[key]);
                result[key]=res[key].toString('base64');
            }
        }
    }catch(e){
        const record=link.record!==previous?link.record:{};
        result={...record,...result,error:e.message,unknown:!!record.unknown};
        if(e.partial && record.session){
            for(const [key,data] of Object.entries(e.partial)){
                result[key]=data.toString("base64");
                fs.writeFileSync(file(record.session+".partial."+key),data);
            }
        }
    }
    log('requests',{...q,...result,completedMs:Date.now()-start});
    if(current===child)current.stdin.write('A'+Buffer.from(JSON.stringify(result)).toString('base64')+'\n');
}
function stop(){
    if(stopped)return;
    stopped=true;child?.stdin.end();
    if(fs.existsSync(file('events.jsonl')))analyze(dir);
}
function connect(){
    const proc=child=spawn('powershell.exe',['-NoProfile','-ExecutionPolicy','Bypass','-File',path.join(__dirname,'relay.ps1'),port,channel],
        {windowsHide:true,stdio:['pipe','pipe','inherit']});
    proc.stdin.on('error',()=>link.abort('serial disconnected'));
    createInterface({input:proc.stdout}).on('line',line=>{
        if(line==='OPEN'){connection++;event('connect');console.log('Listening on '+port+' at 115200 8N1. Ctrl+C stops capture.');}
        if(line.startsWith('Q'))handle(line.slice(1),proc);
        if(line.startsWith('R')){
            const b=Buffer.from(line.slice(1),'base64');
            fs.appendFileSync(file('wire.bin'),b);link.decoder.push(b);
        }
    });
    proc.on('close',()=>{
        if(stopped)return;
        link.abort('serial disconnected');event('disconnect');
        if(connection && reconnect==='True')setTimeout(()=>{if(!stopped)connect();},1000);
        else {stop();process.exitCode=1;}
    });
}
process.on('SIGINT',stop);
connect();
