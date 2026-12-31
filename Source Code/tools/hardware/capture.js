'use strict';
const fs=require('node:fs'), path=require('node:path'), assert=require('node:assert/strict');
const {execFileSync}=require('node:child_process');
const {llvm}=require('../host-tools');
const hash=require('../hash-file');
const {decode}=require('../decode-crash');
const json=file=>JSON.parse(fs.readFileSync(file,'utf8'));

function prepare(source,dir) {
    const build=json(path.join(source,'build.json'));
    assert(build.serialLog && build.buildId,'Expected a -SerialLog build');
    const boot=require('../boot-image'), name=boot.filename(build.storagePolicy);
    const bootMeta=build.storagePolicy && json(path.join(source,'boot-manifest.json'));
    const oldName=name.replace(/^PAVONIS/,'SINO');
    const legacy=bootMeta ? bootMeta.filename===oldName : !fs.existsSync(path.join(source,name));
    const image=path.join(source,legacy?oldName:name);
    if(bootMeta)boot.verify(fs.readFileSync(image),bootMeta,build.storagePolicy,legacy);
    assert.equal(hash(image),build.bootImageSha256,'Wrong boot image');
    fs.mkdirSync(path.dirname(dir),{recursive:true});
    fs.mkdirSync(dir); // No reuse, even for an empty directory.
    fs.mkdirSync(path.join(dir,'user-symbols'));
    const files={'kernel-normal.exe':build.kernelSymbolsSha256};
    for(const [name,sum] of Object.entries(build.userSymbolsSha256||{})){
        assert(/^[\w.-]+\.debug$/.test(name),'Invalid symbol name');
        files['user-symbols/'+name]=sum;
    }
    const missing=[];
    for(const [name,sum] of Object.entries(files)){
        const from=path.join(source,name);
        if(!sum || !fs.existsSync(from) || hash(from)!==sum) {
            missing.push(name);
            console.warn('Missing or mismatched symbol file: '+name);
        } else fs.copyFileSync(from,path.join(dir,name),fs.constants.COPYFILE_EXCL);
    }
    const manifest={started:new Date().toISOString(),buildId:build.buildId,sourceCommit:build.sourceCommit,
        sourceSha256:build.sourceSha256,bootImageSha256:build.bootImageSha256,kernelSha256:build.kernelSha256,
        storagePolicy:build.storagePolicy,imageBytes:build.imageBytes,debugLog:build.debugLog,files,missing};
    fs.writeFileSync(path.join(dir,'manifest.json'),JSON.stringify(manifest,null,2));
}

// Keep raw bytes authoritative. A truncated or unbound record has no inferred PC.
function analyze(dir) {
    const meta=json(path.join(dir,'manifest.json'));
    const verified=name=>{
        const file=path.join(dir,name);
        return Object.hasOwn(meta.files,name) && fs.existsSync(file) && hash(file)===meta.files[name];
    };
    const raw=fs.openSync(path.join(dir,'serial.bin'),'r');
    const out=fs.openSync(path.join(dir,'serial.txt'),'w');
    const result={boots:[],issues:[],crashes:[]};
    let offset=0, boot, pending='', crash=null, ms=0;
    function finishCrash(){
        if(!crash)return;
        const item=crash; crash=null;
        if(!item.frames) {item.error='Incomplete crash report';return;}
        if(item.buildId!==meta.buildId){item.error='Unknown or mismatched Build ID';return;}
        try {
            if(item.user) {
                const m=item.lines.join('\n').match(/ program=([a-z0-9_-]+)\.xqtb /i);
                assert(m && verified('user-symbols/'+m[1]+'.debug'),'Missing or mismatched user symbols');
                item.decoded=decode(dir,item.lines.join('\n'));
                assert(item.decoded,'Incomplete user trace');
            } else {
                assert(verified('kernel-normal.exe'),'Missing or mismatched kernel symbols');
                const addresses=item.frames.map((pc,i)=>'0x'+(Number(pc)-(i||item.software?1:0)).toString(16));
                const lines=execFileSync(llvm('llvm-addr2line'),['-f','-C','-e',path.join(dir,'kernel-normal.exe'),...addresses],
                    {encoding:'utf8',windowsHide:true,timeout:10000}).trimEnd().split(/\r?\n/);
                if (lines.length!==2*addresses.length) throw Error("Incomplete llvm-addr2line response");
                item.decoded=item.frames.map((pc,i)=>pc+' '+lines[2*i]+' '+lines[2*i+1]).join('\n');
            }
        } catch(e){item.error=e.message;}
    }
    function begin(){
        finishCrash();
        boot={generation:result.boots.length+1,ms,buildId:null};
        result.boots.push(boot);
    }
    function line(text){
        const id=text.match(/^(?:PAVONIS|SINO) BUILD ID: ([\w.-]{1,64})$/);
        // HP firmware can send an ANSI setup line before the first loader marker.
        if(meta.protocol===1 && !boot && /^(?:\\x1b\[[0-9;=]*[A-Za-z])+$/.test(text))
            return fs.writeSync(out,'['+ms+'ms firmware] '+text+'\n');
        if(!boot && !text)return fs.writeSync(out,'['+ms+'ms unknown]\n');
        if(!boot || text==='LDR ENTER' || (id && boot.buildId))begin();
        if(id) {
            boot.buildId=id[1];
            if(id[1]!==meta.buildId)result.issues.push('Build ID mismatch: '+id[1]);
        }
        fs.writeSync(out,'['+ms+'ms #'+boot.generation+' '+(boot.buildId||'unknown')+'] '+text+'\n');
        if(/^(USER crash pid=|KERNEL exception:|KERNEL PANIC:)/.test(text)){
            finishCrash();
            crash={generation:boot.generation,buildId:boot.buildId,ms,user:text.startsWith('USER'),
                software:text.startsWith('KERNEL PANIC:'),lines:[]};
            result.crashes.push(crash);
        }
        if(!crash)return;
        crash.lines.push(text);
        if(/^ trace:(?: 0x[\da-f]{8}){1,16}$/i.test(text)){
            crash.frames=text.slice(7).trim().split(' ');
            finishCrash();
        } else if(crash.lines.length>=5) finishCrash();
    }
    function boundary(kind){
        if(pending)fs.writeSync(out,'['+ms+'ms partial] '+pending+'\n');
        pending='';finishCrash();boot=null;
        fs.writeSync(out,'['+ms+'ms '+kind+']\n');
    }
    try {
        const bytes=Buffer.alloc(4096);
        for(const row of fs.readFileSync(path.join(dir,'events.jsonl'),'utf8').split(/\r?\n/)){
            if(!row)continue;
            const e=JSON.parse(row);
            assert.equal(e.offset,offset,'Capture offset mismatch');
            ms=e.ms;
            if(e.kind!=='data'){boundary(e.kind);continue;}
            assert(e.bytes>0 && e.bytes<=bytes.length);
            assert.equal(fs.readSync(raw,bytes,0,e.bytes,offset),e.bytes,'Truncated capture');
            offset+=e.bytes;
            for(const b of bytes.subarray(0,e.bytes)){
                if(b===10){line(pending.replace(/\r$/,''));pending='';}
                else {
                    pending+=b===13 || (b>=32 && b<=126)?String.fromCharCode(b):'\\x'+b.toString(16).padStart(2,'0');
                    if(pending.length>=8192)boundary('line limit');
                }
            }
        }
        boundary('end');
        if(offset!==fs.fstatSync(raw).size)result.issues.push('Raw tail without timestamp');
        if(!result.boots.some(b=>b.buildId===meta.buildId))result.issues.push('No matching Build ID');
        for(const c of result.crashes)fs.writeSync(out,'\n#'+c.generation+' '+(c.error||c.decoded)+'\n');
        fs.writeFileSync(path.join(dir,'analysis.json'),JSON.stringify(result,null,2));
        return result;
    } finally {fs.closeSync(raw);fs.closeSync(out);}
}
module.exports={prepare,analyze};
if(require.main===module){
    const [action,dir,to]=process.argv.slice(2);
    if(action==='prepare')prepare(dir,to);
    else if(action==='analyze'){
        const result=analyze(dir);
        for(const msg of result.issues)console.warn(msg);
        for(const item of result.crashes)console.log(item.error||item.decoded);
    } else throw Error('Expected prepare <build> <output> or analyze <output>');
}
