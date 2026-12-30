'use strict';
// The only destinations are new regular files in this run's private directory.
// Never accept a caller-supplied device or disk filename.
const assert=require('node:assert/strict'),fs=require('node:fs'),crypto=require('node:crypto'),path=require('node:path');
const {execFileSync}=require('node:child_process');
const {plan,checkLayout,sha,p1,p2,end,capacity,uuid}=require('../../tools/hardware/system-plan');
const hash=require('../../tools/hash-file');
const MiB=1048576;
function read(fd,at,size){
    const b=Buffer.alloc(size);
    assert.equal(fs.readSync(fd,b,0,size,at),size);
    return b;
}
function write(fd,at,b){
    assert.equal(fs.writeSync(fd,b,0,b.length,at),b.length);
}
function sparse(name,size){
    const fd=fs.openSync(name,'wx+');
    try{
        if(process.platform==='win32')execFileSync('fsutil.exe',['sparse','setflag',name],{windowsHide:true});
        fs.ftruncateSync(fd,size);
    }finally{fs.closeSync(fd);}
}
// Hash even holes. Skip all-zero chunks only on a freshly created destination.
function scan(fd,at,bytes,dest=null,to=0){
    const buf=Buffer.alloc(MiB),zeros=Buffer.alloc(MiB),d=crypto.createHash('sha256');
    for(let i=0;i<bytes;i+=MiB){
        const n=Math.min(bytes-i,MiB);
        assert.equal(fs.readSync(fd,buf,0,n,at+i),n);
        const part=buf.subarray(0,n);
        d.update(part);
        if(dest!==null && !part.equals(zeros.subarray(0,n)))write(dest,to+i,part);
    }
    return d.digest('hex');
}
function access(file,mode,fn){
    const fd=fs.openSync(file,mode);
    try{return fn(fd);}finally{fs.closeSync(fd);}
}
function linux(root,args){
    // WSL automount can be disabled. Expose only this freshly-created
    // fixture directory and use a fixed relative file within that mount.
    const input=[
        'set -eu',
        'export LC_ALL=C',
        'work=$(mktemp -d)',
        'cleanup() { cd /; if mountpoint -q "$work"; then umount "$work"; fi; rmdir "$work"; }',
        'trap cleanup EXIT',
        'mount -t drvfs "$1" "$work"',
        'shift',
        'cd "$work"',
        'test -f seed.ext2 && test ! -L seed.ext2 || exit 1',
        '"$@" </dev/null'
    ].join('\n')+'\n';
    return execFileSync('wsl.exe',['-d','Debian','-u','root','--cd','/root','--','bash','-s','--',root,...args],
        {input,windowsHide:true,encoding:'utf8',timeout:120000,env:{...process.env,WSL_UTF8:'1'}});
}
function identity(fd){
    const s=fs.fstatSync(fd,{bigint:true});
    assert(s.isFile() && s.nlink===1n && s.size===BigInt(capacity),'private disk required');
    return s.dev+':'+s.ino;
}
function inspect(fd){
    const mbr=read(fd,0,512),sb=read(fd,p2+1024,1024);
    checkLayout(mbr,sb);
    return {mbr,sb,p2Hash:scan(fd,p2,end-p2)};
}
function fixture(root){
    const original=path.join(root,'baseline.raw'),seed=path.join(root,'seed.ext2');
    sparse(original,capacity);
    sparse(seed,end-p2);
    fs.mkdirSync(path.join(root,'seed','user'),{recursive:true});
    fs.writeFileSync(path.join(root,'seed','user','preserved'),'before migration');
    linux(root,['/usr/sbin/mke2fs','-q','-t','ext2','-b','4096','-N','65536',
        '-O','none,filetype,sparse_super,large_file','-E','lazy_itable_init=0','-L','SINO',
        '-U','36801d74-b845-4b93-a92f-39c96308216a','-d','seed','seed.ext2']);
    const mbr=Buffer.alloc(512);
    crypto.randomBytes(4).copy(mbr,440);
    mbr[446]=128;mbr[450]=mbr[466]=131;mbr.writeUInt16LE(0xaa55,510);
    mbr.writeUInt32LE(p1/512,454);mbr.writeUInt32LE((p2-p1)/512,458);
    mbr.writeUInt32LE(p2/512,470);mbr.writeUInt32LE((end-p2)/512,474);
    // Only this unmounted private seed may be relabelled. Never migrate during deployment.
    const superblock=()=>access(seed,'r',fd=>read(fd,1024,1024));
    const before=superblock();
    assert.throws(()=>checkLayout(mbr,before),/P2 identity/);
    linux(root,['/usr/sbin/e2fsck','-fn','seed.ext2']);
    const oldCopy=path.join(root,'pre-migration.ext2');
    sparse(oldCopy,end-p2);
    const saved=access(oldCopy,'r+',dst=>access(seed,'r',src=>scan(src,0,end-p2,dst)));
    assert.equal(access(oldCopy,'r',fd=>scan(fd,0,end-p2)),saved);
    linux(root,['/usr/sbin/e2label','seed.ext2','PAVO']);
    linux(root,['/usr/sbin/e2fsck','-fn','seed.ext2']);
    const after=superblock();
    checkLayout(mbr,after);
    assert.deepEqual(after.subarray(104,120),before.subarray(104,120));
    access(original,'r+',fd=>{
        write(fd,0,mbr);
        for(const at of [512,p1-512,p1,p1+700*1024,p2-512,end,capacity-512])write(fd,at,Buffer.alloc(512,71));
        access(seed,'r',src=>scan(src,0,end-p2,fd,p2));
        fs.fsyncSync(fd);
    });
    function clone(name){
        const dest=path.join(root,name+'.raw');
        sparse(dest,capacity);
        const expected=access(dest,'r+',fd=>{
            access(original,'r',src=>{
                scan(src,0,end+512,fd);
                write(fd,capacity-512,read(src,capacity-512,512));
            });
            fs.fsyncSync(fd);
            return identity(fd);
        });
        return {file:dest,expected,writes:[]};
    }
    function backup(file,name){
        const output=path.join(root,name+'.ext2');
        sparse(output,end-p2);
        const digest=access(file,'r',fd=>{
            const sector=read(fd,0,512);
            assert(sector.equals(mbr));
            checkLayout(sector,read(fd,p2+1024,1024));
            fs.writeFileSync(path.join(root,name+'.mbr'),sector,{flag:'wx'});
            return access(output,'r+',dest=>{
                const value=scan(fd,p2,end-p2,dest);
                fs.fsyncSync(dest);
                return value;
            });
        });
        assert.equal(hash(output),digest);
        fs.writeFileSync(output+'.fsck',linux(root,['/usr/sbin/e2fsck','-fn',path.basename(output)]));
        return {file:path.basename(output),bytes:end-p2,sha256:digest,mbr:sha(mbr),uuid};
    }
    function validate(disk,source,copy){
        return access(disk.file,'r',fd=>{
            const state=inspect(fd);
            assert(state.mbr.equals(mbr),'disk signature or table changed');
            if(copy){
                const file=path.join(root,copy.file);
                assert.equal(fs.statSync(file).size,end-p2);
                assert.equal(hash(file),copy.sha256,'backup digest');
            }
            const ranges=plan({...source,...state,bytes:capacity,logical:512,
                identity:identity(fd),expected:disk.expected,backup:copy});
            return {ranges,before:state.p2Hash};
        });
    }
    function deploy(disk,source,copy,interrupt=false){
        const result=validate(disk,source,copy);
        const {ranges}=result;
        const gap=ranges.find(r=>r.name==='kernel').end;
        const tail=ranges[0].end;
        const guards=fd=>[scan(fd,gap,p1-gap),scan(fd,tail,p2-tail),sha(read(fd,end,512)),sha(read(fd,capacity-512,512))];
        const before=access(disk.file,'r+',fd=>{
            assert.equal(identity(fd),disk.expected);
            assert(read(fd,0,512).equals(mbr));
            const saved=guards(fd);
            for(const r of ranges){
                const stop=interrupt?r.start+Math.floor((r.end-r.start)/1024)*512:r.end;
                write(fd,r.start,source.image.subarray(r.start,stop));
                fs.fsyncSync(fd);
                disk.writes.push([r.start,stop]);
                if(interrupt)break;
            }
            return saved;
        });
        return access(disk.file,'r',fd=>{
            const state=inspect(fd);
            assert(state.mbr.subarray(440).equals(mbr.subarray(440)));
            assert.equal(state.p2Hash,result.before);
            assert.deepEqual(guards(fd),before);
            if(interrupt){
                assert(state.mbr.equals(mbr));
                assert(!read(fd,p1,tail-p1).equals(source.image.subarray(p1)));
                assert(read(fd,p1,disk.writes[0][1]-p1).equals(source.image.subarray(p1,disk.writes[0][1])));
            }else{
                for(const r of ranges)assert.equal(sha(read(fd,r.start,r.end-r.start)),r.sha256);
            }
            return {...result,after:state.p2Hash,protectedMbr:sha(state.mbr.subarray(440)),guards:before,writes:disk.writes.slice()};
        });
    }
    return {original,clone,backup,deploy,validate};
}
module.exports={fixture,read,access,inspect};
